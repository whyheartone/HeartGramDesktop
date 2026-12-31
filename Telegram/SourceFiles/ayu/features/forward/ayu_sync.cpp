// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/forward/ayu_sync.h"

#include "api/api_common.h"
#include "api/api_sending.h"
#include "apiwrap.h"
#include "ayu/utils/telegram_helpers.h"
#include "base/base_file_utilities.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/file_utilities.h"
#include "core/mime_type.h"
#include "data/data_channel.h"
#include "data/data_document.h"
#include "data/data_file_origin.h"
#include "data/data_peer.h"
#include "data/data_photo.h"
#include "data/data_photo_media.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_helpers.h"
#include "iv/iv_rich_page.h"
#include "main/main_session.h"
#include "storage/localimageloader.h"
#include "ui/image/image.h"

#include <QtCore/QBuffer>
#include <algorithm>
#include <mutex>
#include <utility>

namespace AyuSync {
namespace {

constexpr auto kDocumentDownloadTimeout = std::chrono::minutes(15);
constexpr auto kDownloadWaitStep = std::chrono::milliseconds(100);

enum class DownloadWaitResult {
	Completed,
	Cancelled,
	TimedOut,
};

struct ActiveDocumentDownload {
	QString path;
	QString readyPath;
	TimedCountDownLatch done{ 1 };
	rpl::lifetime lifetime;
	int consumers = 1;
	bool allowSizeFallback = false;
};

struct DocumentDownloadRegistration {
	std::shared_ptr<ActiveDocumentDownload> state;
	bool owner = false;
};

using ActiveDocumentDownloads = base::flat_map<
	DocumentData*,
	std::shared_ptr<ActiveDocumentDownload>>;

[[nodiscard]] std::mutex &DocumentDownloadsMutex() {
	static auto result = std::mutex();
	return result;
}

[[nodiscard]] ActiveDocumentDownloads &DocumentDownloads() {
	static auto result = ActiveDocumentDownloads();
	return result;
}

[[nodiscard]] DocumentDownloadRegistration RegisterDocumentDownload(
		not_null<DocumentData*> document) {
	const auto lock = std::lock_guard(DocumentDownloadsMutex());
	auto &active = DocumentDownloads();
	const auto i = active.find(document);
	if (i != active.end()) {
		++i->second->consumers;
		return { i->second, false };
	}
	auto state = std::make_shared<ActiveDocumentDownload>();
	active.emplace(document, state);
	return { std::move(state), true };
}

void FinishDocumentDownload(
		DocumentData *document,
		const std::shared_ptr<ActiveDocumentDownload> &state) {
	{
		const auto lock = std::lock_guard(DocumentDownloadsMutex());
		auto &active = DocumentDownloads();
		const auto i = active.find(document);
		if (i != active.end() && i->second == state) {
			active.erase(i);
		}
	}
	state->done.countDown();
}

void ReleaseDocumentDownloadConsumer(
		DocumentData *document,
		const std::shared_ptr<ActiveDocumentDownload> &state) {
	auto released = false;
	{
		const auto lock = std::lock_guard(DocumentDownloadsMutex());
		Expects(state->consumers > 0);
		--state->consumers;
		if (state->consumers == 0) {
			auto &active = DocumentDownloads();
			const auto i = active.find(document);
			if (i != active.end() && i->second == state) {
				active.erase(i);
				released = true;
			}
		}
	}
	if (released) {
		state->done.countDown();
		crl::on_main([state] { state->lifetime.destroy(); });
	}
}

[[nodiscard]] DownloadWaitResult WaitForDownload(
		TimedCountDownLatch &done,
		std::chrono::milliseconds timeout,
		const Fn<bool()> &cancelled) {
	const auto deadline = std::chrono::steady_clock::now() + timeout;
	while (true) {
		if (done.await(std::chrono::milliseconds(0))) {
			return DownloadWaitResult::Completed;
		}
		if (cancelled && cancelled()) {
			return DownloadWaitResult::Cancelled;
		}
		const auto remaining = std::chrono::duration_cast<
			std::chrono::milliseconds>(
			deadline - std::chrono::steady_clock::now());
		if (remaining <= std::chrono::milliseconds(0)) {
			return DownloadWaitResult::TimedOut;
		}
		if (done.await(std::min(
				remaining,
				kDownloadWaitStep))) {
			return DownloadWaitResult::Completed;
		}
	}
}

[[nodiscard]] bool SameFilePath(const QString &left, const QString &right) {
	const auto leftInfo = QFileInfo(left);
	const auto rightInfo = QFileInfo(right);
	const auto leftCanonical = leftInfo.canonicalFilePath();
	const auto rightCanonical = rightInfo.canonicalFilePath();
	if (!leftCanonical.isEmpty() && !rightCanonical.isEmpty()) {
		return leftCanonical == rightCanonical;
	}
#ifdef Q_OS_WIN
	return leftInfo.absoluteFilePath().compare(
		rightInfo.absoluteFilePath(),
		Qt::CaseInsensitive) == 0;
#else // Q_OS_WIN
	return leftInfo.absoluteFilePath() == rightInfo.absoluteFilePath();
#endif // !Q_OS_WIN
}

[[nodiscard]] bool FileHasExactSize(const QString &path, int64 expectedSize) {
	const auto info = QFileInfo(path);
	return !path.isEmpty()
		&& info.isFile()
		&& info.size() == expectedSize;
}

[[nodiscard]] bool DocumentReady(
		not_null<DocumentData*> document,
		const QString &path) {
	const auto loaded = document->filepath(true);
	return !path.isEmpty()
		&& !loaded.isEmpty()
		&& SameFilePath(path, loaded)
		&& FileHasExactSize(path, document->size);
}

void CompleteDocumentDownload(
		not_null<DocumentData*> document,
		const std::shared_ptr<ActiveDocumentDownload> &state) {
	if (document->loading()) {
		return;
	}
	const auto released = state->done.await(std::chrono::milliseconds(0));
	const auto ready = state->allowSizeFallback
		? FileHasExactSize(state->path, document->size)
		: (document->status != FileDownloadFailed
			&& !document->cancelled()
			&& DocumentReady(document, state->path));
	if (!ready) {
		QFile::remove(state->path);
		state->path.clear();
	} else if (!released) {
		state->readyPath = state->path;
	}
	state->lifetime.destroy();
	if (!released) {
		FinishDocumentDownload(document, state);
	}
}

[[nodiscard]] QString GeneratedDocumentName(
		not_null<DocumentData*> document,
		const QString &prefix,
		const QString &extension) {
	return prefix
		+ QString::number(document->getDC())
		+ u"_"_q
		+ QString::number(document->id)
		+ extension;
}

[[nodiscard]] QString DocumentFileName(not_null<DocumentData*> document) {
	if (!document->filename().isEmpty()) {
		return base::FileNameFromUserString(document->filename());
	}
	if (document->isVoiceMessage()) {
		return GeneratedDocumentName(document, u"audio_"_q, u".ogg"_q);
	}
	if (document->isVideoMessage()) {
		return GeneratedDocumentName(document, u"round_"_q, u".mp4"_q);
	}
	if (document->isGifv()) {
		return GeneratedDocumentName(document, u"gif_"_q, u".gif"_q);
	}
	if (document->isVideoFile()) {
		return GeneratedDocumentName(document, u"video_"_q, u".mp4"_q);
	}
	return {};
}

QString pathForSave(not_null<Main::Session*> session) {
	auto path = Core::App().settings().downloadPath();
	if (path.isEmpty()) {
		return File::DefaultDownloadPath(session);
	}
	if (path == FileDialog::Tmp()) {
		return session->local().tempDirectory();
	}
	return path;
}

[[nodiscard]] QString LoadDocumentPath(
		not_null<Main::Session*> session,
		not_null<DocumentData*> data,
		Data::FileOrigin origin,
		const Fn<bool()> &cancelled,
		const DocumentFile &file,
		const QString &directory) {
	const auto expectedSize = file.size;
	const auto registration = RegisterDocumentDownload(data);
	const auto releaseConsumer = gsl::finally([&] {
		ReleaseDocumentDownloadConsumer(data, registration.state);
	});
	if (!registration.owner) {
		const auto waitResult = WaitForDownload(
				registration.state->done,
				kDocumentDownloadTimeout,
				cancelled);
		if (waitResult != DownloadWaitResult::Completed) {
			return {};
		}
		const auto path = registration.state->readyPath;
		return FileHasExactSize(path, expectedSize) ? path : QString();
	}
	auto registrationActive = true;
	auto reserved = false;
	const auto cleanup = gsl::finally([&] {
		if (!registrationActive) {
			return;
		}
		if (reserved) {
			QFile::remove(registration.state->path);
		}
		registration.state->path.clear();
		FinishDocumentDownload(data, registration.state);
	});
	auto path = file.path;
	if (FileHasExactSize(path, expectedSize)) {
		registration.state->path = path;
		registration.state->readyPath = path;
		registrationActive = false;
		FinishDocumentDownload(data, registration.state);
		return path;
	}
	if (directory.isEmpty() || file.displayName.isEmpty()) {
		return {};
	}
	while (!cancelled()) {
		path = filedialogNextFilename(file.displayName, QString(), directory);
		if (path.isEmpty()) {
			return {};
		}
		if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
			return {};
		}
		auto reservation = QFile(path);
		if (reservation.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
			reservation.close();
			reserved = true;
			break;
		}
		if (!QFile::exists(path)) {
			return {};
		}
	}
	registration.state->path = path;
	if (!reserved || cancelled()) {
		return {};
	}

	const auto state = registration.state;
	auto started = false;
	crl::on_main_sync([=, &started] {
		if (cancelled()) {
			return;
		}
		started = true;
		const auto documentId = data->id;
		data->save(origin, path);
		state->allowSizeFallback = !data->loading();
		if (!data->loading()) {
			CompleteDocumentDownload(data, state);
			return;
		}

		session->data().documentLoadProgress(
		) | rpl::filter([=](not_null<DocumentData*> changed) {
			return changed->id == documentId
				&& !changed->loading();
		}) | rpl::on_next([=](not_null<DocumentData*> changed) {
			CompleteDocumentDownload(changed, state);
		}, state->lifetime);
	});
	if (!started) {
		return {};
	}
	registrationActive = false;
	const auto waitResult = WaitForDownload(
			registration.state->done,
			kDocumentDownloadTimeout,
			cancelled);
	if (waitResult != DownloadWaitResult::Completed) {
		return {};
	}
	path = registration.state->readyPath;
	return FileHasExactSize(path, expectedSize) ? path : QString();
}

} // namespace

DocumentFile loadDocumentSync(
		not_null<Main::Session*> session,
		not_null<DocumentData*> data,
		Data::FileOrigin origin,
		const Fn<bool()> &cancelled) {
	auto file = DocumentFile();
	auto directory = QString();
	crl::on_main_sync([&] {
		if (cancelled()) {
			return;
		}
		directory = pathForSave(session);
		file.displayName = DocumentFileName(data);
		file.path = data->filepath(true);
		file.size = data->size;
		file.sticker = (data->sticker() != nullptr);
		file.type = data->isVoiceMessage()
			? SendMediaType::Audio
			: data->isVideoMessage()
			? SendMediaType::Round
			: (data->isVideoFile() || data->isGifv())
			? SendMediaType::Photo
			: SendMediaType::File;
		file.playable = file.type == SendMediaType::Photo
			|| file.type == SendMediaType::Audio
			|| data->isSong()
			|| data->isAudioFile();
	});
	if (cancelled()) {
		return {};
	}
	file.path = LoadDocumentPath(session, data, origin, cancelled, file, directory);
	return file;
}

DocumentFiles loadDocuments(
		not_null<Main::Session*> session,
		const std::vector<ForwardItem> &items,
		const Fn<bool()> &cancelled) {
	auto result = DocumentFiles();
	for (const auto &item : items) {
		if (cancelled()) {
			break;
		}
		const auto data = item.document;
		if (data && result.find(data) == result.end()) {
			auto file = loadDocumentSync(session, data, item.id, cancelled);
			if (!file.path.isEmpty()) {
				result.emplace(data, std::move(file));
			}
		}
	}
	return result;
}

void forwardMessagesSync(
		not_null<Main::Session*> session,
		const MessageIdsList &ids,
		const ApiWrap::SendAction &action,
		Data::ForwardOptions options,
		const Fn<bool()> &cancelled) {
	const auto latch = std::make_shared<TimedCountDownLatch>(1);
	crl::on_main([=] {
		if (cancelled()) {
			return;
		}
		auto items = session->data().idsToItems(ids);
		if (items.empty()) {
			latch->countDown();
		} else {
			session->api().forwardMessages(
				Data::ResolvedForwardDraft(std::move(items), options),
				action,
				[=] { latch->countDown(); });
		}
	});
	(void)WaitForDownload(*latch, std::chrono::minutes(1), cancelled);
}

QByteArray loadPhotoSync(
		not_null<Main::Session*> session,
		not_null<PhotoData*> photo,
		Data::FileOrigin origin,
		const Fn<bool()> &cancelled) {
	// Never infer ownership of a download from its filename or byte count.
	// Snapshot just this photo. FileLoadTask keeps its bytes until upload.
	struct Result {
		QByteArray bytes;
		QImage image;
	};
	const auto result = std::make_shared<Result>();
	const auto latch = std::make_shared<TimedCountDownLatch>(1);
	const auto lifetime = std::make_shared<rpl::lifetime>();
	crl::on_main([=] {
		if (cancelled()) {
			latch->countDown();
			return;
		}
		const auto view = photo->createMediaView();
		if (!view) {
			latch->countDown();
			return;
		}
		const auto collect = [=] {
			constexpr auto large = Data::PhotoSize::Large;
			if (!cancelled() && view->loaded()) {
				result->bytes = view->videoContent(large);
				if (result->bytes.isEmpty()) {
					result->bytes = view->imageBytes(large);
				}
				if (result->bytes.isEmpty()) {
					if (const auto image = view->image(large)) {
						result->image = image->original();
					}
				}
			}
			latch->countDown();
		};
		view->wanted(Data::PhotoSize::Large, origin);
		if (view->loaded()) {
			collect();
			return;
		}
		session->downloaderTaskFinished(
		) | rpl::filter([=] {
			return cancelled() || view->loaded() || photo->cancelled();
		}) | rpl::take(1) | rpl::on_next(collect, *lifetime);
	});

	const auto ready = WaitForDownload(*latch, std::chrono::minutes(5), cancelled);
	crl::on_main([lifetime] { lifetime->destroy(); });
	if (ready != DownloadWaitResult::Completed || cancelled()) {
		return {};
	}
	if (result->bytes.isEmpty() && !result->image.isNull()) {
		auto buffer = QBuffer(&result->bytes);
		if (!buffer.open(QIODevice::WriteOnly) || !result->image.save(&buffer, "JPG")) {
			return {};
		}
	}
	return std::move(result->bytes);
}

namespace {

// Subscribe before dispatch so a synchronous acknowledgement cannot be lost.
template <typename Send>
void SendAndWait(
		not_null<Main::Session*> session,
		const Api::SendAction &action,
		const Fn<bool()> &cancelled,
		Send send) {
	const auto latch = std::make_shared<TimedCountDownLatch>(1);
	const auto lifetime = std::make_shared<rpl::lifetime>();
	crl::on_main([=, send = std::move(send)]() mutable {
		if (cancelled()) {
			return;
		}
		const auto peerId = action.history->peer->id;
		session->data().itemIdChanged(
		) | rpl::filter([=](const Data::Session::IdChange &update) {
			return peerId == update.newId.peer;
		}) | rpl::on_next([=] {
			latch->countDown();
		}, *lifetime);
		send();
	});
	(void)WaitForDownload(*latch, std::chrono::minutes(5), cancelled);
	crl::on_main([lifetime] { lifetime->destroy(); });
}

} // namespace

void sendMessageSync(
		not_null<Main::Session*> session,
		Api::MessageToSend &&message,
		const Fn<bool()> &cancelled) {
	const auto action = message.action;
	SendAndWait(session, action, cancelled, [=, message = std::move(message)]() mutable {
		session->api().sendMessage(std::move(message));
	});
}

void sendDocumentSync(
		not_null<Main::Session*> session,
		Ui::PreparedGroup &group,
		SendMediaType type,
		TextWithTags &&caption,
		const Api::SendAction &action,
		const Fn<bool()> &cancelled) {
	auto groupId = std::make_shared<SendingAlbum>();
	groupId->groupId = base::RandomValue<uint64>();

	SendAndWait(session, action, cancelled, [=,
			lst = std::move(group.list),
			caption = std::move(caption)]() mutable {
		const auto size = lst.files.size();
		if (!lst.files.empty()) {
			lst.files.front().caption = std::move(caption);
		}
		session->api().sendFiles(
			std::move(lst),
			type,
			size > 1 ? groupId : nullptr,
			action);
	});
}

void sendStickerSync(
		not_null<Main::Session*> session,
		Api::MessageToSend &&message,
		not_null<DocumentData*> document,
		const Fn<bool()> &cancelled) {
	const auto action = message.action;
	SendAndWait(session, action, cancelled, [=, message = std::move(message)]() mutable {
		Api::SendExistingDocument(std::move(message), document, std::nullopt);
	});
}

void sendVoiceSync(
		not_null<Main::Session*> session,
		const QByteArray &data,
		not_null<DocumentData*> document,
		Api::MessageToSend &&message,
		const Fn<bool()> &cancelled) {
	const auto action = message.action;

	SendAndWait(session, action, cancelled, [=, caption = std::move(message.textWithTags)]() mutable {
		const auto round = document->round();
		const auto *voice = document->voice();
		const auto to = FileLoadTo(
			action.history->peer->id,
			action.options,
			action.replyTo,
			action.replaceMediaOf);
		session->api().fileLoader()->addTask(
			std::make_unique<FileLoadTask>(FileLoadTask::VoiceArgs{
				.session = session,
				.voice = data,
				.duration = document->duration(),
				.waveform = (voice
					&& !voice->waveform.isEmpty()
					&& voice->waveform.front() >= 0)
					? voice->waveform
					: VoiceWaveform(),
				.video = document->isVideoMessage(),
				.to = to,
				.caption = std::move(caption),
				.displayMetadata = round
					? Data::SerializeVideoMessageShapes(round->events)
					: std::nullopt,
			}));
	});
}

namespace {

[[nodiscard]] MTPInputMedia UploadedInputMedia(
	const std::shared_ptr<FilePrepareResult> &prepared,
	const Api::RemoteFileInfo &info) {
	if (prepared->type == SendMediaType::Photo) {
		return MTP_inputMediaUploadedPhoto(
			MTP_flags(0),
			info.file,
			MTP_vector<MTPInputDocument>(),
			MTP_int(0),
			MTPInputDocument());
	}

	auto attributes = QVector<MTPDocumentAttribute>();
	prepared->document.match([&](const MTPDdocument &data)
							 {
								 attributes = data.vattributes().v;
							 },
							 [](const auto &)
							 {
							 });
	if (attributes.isEmpty()) {
		attributes.push_back(MTP_documentAttributeFilename(MTP_string(prepared->filename)));
	}

	using Flag = MTPDinputMediaUploadedDocument::Flag;
	auto flags = MTPDinputMediaUploadedDocument::Flags();
	if (prepared->forceFile) {
		flags |= Flag::f_force_file;
	}
	if (info.thumb) {
		flags |= Flag::f_thumb;
	}
	return MTP_inputMediaUploadedDocument(
		MTP_flags(flags),
		info.file,
		info.thumb.value_or(MTPInputFile()),
		MTP_string(prepared->filemime),
		MTP_vector<MTPDocumentAttribute>(std::move(attributes)),
		MTP_vector<MTPInputDocument>(),
		MTPInputPhoto(),
		MTP_int(0),
		MTP_int(0));
}

} // namespace

UploadedFile uploadFileSync(
		not_null<Main::Session*> session,
		const Api::SendAction &action,
		Ui::PreparedFile &&file,
		SendMediaType type,
		bool forceFile,
		const Fn<bool()> &cancelled) {
	if (cancelled() || (type == SendMediaType::Photo
			? file.content.isEmpty()
			: !FileHasExactSize(file.path, file.size))) {
		return {};
	}
	// FileLoadTask expects decoded metadata for images passed in memory.
	if (type == SendMediaType::Photo) {
		file.information = FileLoadTask::ReadMediaInformation(
			QString(), file.content, Core::MimeTypeForData(file.content).name());
	}
	auto task = std::unique_ptr<FileLoadTask>();
	crl::on_main_sync([&] {
		if (cancelled()) {
			return;
		}
		task = std::make_unique<FileLoadTask>(FileLoadTask::Args{
			.session = session,
			.filepath = std::move(file.path),
			.content = std::move(file.content),
			.information = std::move(file.information),
			.type = type,
			.to = FileLoadTo(action.history->peer->id, Api::SendOptions(), FullReplyTo(), MsgId()),
			.forceFile = forceFile,
			.sendLargePhotos = (type == SendMediaType::Photo),
			.displayName = std::move(file.displayName),
		});
	});
	if (!task || cancelled()) {
		return {};
	}
	task->process({ .generateGoodThumbnail = false });
	const auto prepared = task->peekResult();
	if (cancelled() || !prepared || prepared->filesize <= 0
		|| (type == SendMediaType::Photo && prepared->type != SendMediaType::Photo)) {
		return {};
	}

	const auto info = std::make_shared<std::optional<Api::RemoteFileInfo>>();
	auto uploadLatch = std::make_shared<TimedCountDownLatch>(1);
	auto lifetime = std::make_shared<rpl::lifetime>();

	crl::on_main([=]
	{
		if (cancelled()) {
			return;
		}
		const auto uploadId = FullMsgId(
			action.history->peer->id,
			session->data().nextLocalMessageId());
		lifetime->add([owner = base::make_weak(session.get()), uploadId, uploadLatch] {
			if (const auto strong = owner.get();
					strong && !uploadLatch->await(std::chrono::milliseconds(0))) {
				strong->uploader().cancel(uploadId);
			}
		});
		const auto ready = [=](const Storage::UploadedMedia &data)
		{
			if (data.fullId != uploadId) {
				return;
			}
			*info = data.info;
			uploadLatch->countDown();
		};
		const auto failed = [=](const FullMsgId &id)
		{
			if (id == uploadId) {
				uploadLatch->countDown();
			}
		};

		session->uploader().photoReady() | rpl::on_next(ready, *lifetime);
		session->uploader().documentReady() | rpl::on_next(ready, *lifetime);
		session->uploader().photoFailed() | rpl::on_next(failed, *lifetime);
		session->uploader().documentFailed() | rpl::on_next(failed, *lifetime);

		session->uploader().upload(uploadId, prepared);
	});

	const auto uploadFinished = WaitForDownload(
		*uploadLatch, std::chrono::minutes(30), cancelled);
	crl::on_main([lifetime = base::take(lifetime)]
	{
		lifetime->destroy();
	});

	if (uploadFinished != DownloadWaitResult::Completed
		|| cancelled()
		|| !info->has_value()) {
		return {};
	}

	const auto result = std::make_shared<UploadedFile>();
	auto mediaLatch = std::make_shared<TimedCountDownLatch>(1);

	crl::on_main([=]
	{
		if (cancelled()) {
			return;
		}
		session->api().request(MTPmessages_UploadMedia(
			MTP_flags(0),
			MTPstring(),
			action.history->peer->input(),
			UploadedInputMedia(prepared, **info)
		)).done([=](const MTPMessageMedia &media)
		{
			if (cancelled()) {
				mediaLatch->countDown();
				return;
			}
			media.match([&](const MTPDmessageMediaPhoto &data)
						{
							const auto photo = data.vphoto();
							if (photo && photo->type() == mtpc_photo) {
								result->photo = session->data().processPhoto(*photo);
							}
						},
						[&](const MTPDmessageMediaDocument &data)
						{
							const auto document = data.vdocument();
							if (document && document->type() == mtpc_document) {
								result->document = session->data().processDocument(*document);
							}
						},
						[](const auto &)
						{
						});
			mediaLatch->countDown();
		}).fail([=](const MTP::Error &)
		{
			mediaLatch->countDown();
		}).send();
	});

	const auto ready = WaitForDownload(*mediaLatch, std::chrono::minutes(5), cancelled);
	return (ready == DownloadWaitResult::Completed && !cancelled())
		? *result
		: UploadedFile();
}

std::shared_ptr<const Iv::RichPage> loadFullRichPageSync(
		not_null<Main::Session*> session,
		FullMsgId itemId,
		const Fn<bool()> &cancelled) {
	const auto resolved = std::make_shared<std::shared_ptr<const Iv::RichPage>>();
	auto latch = std::make_shared<TimedCountDownLatch>(1);

	crl::on_main([=]
	{
		if (cancelled()) {
			return;
		}
		const auto item = session->data().message(itemId);
		if (!item) {
			latch->countDown();
			return;
		}
		if (const auto full = item->fullRichPage()) {
			*resolved = full;
			latch->countDown();
			return;
		}

		const auto page = item->richPage();
		if (!page) {
			latch->countDown();
			return;
		}
		if (!page->part || item->isLocal() || item->isDeleted()) {
			*resolved = page;
			latch->countDown();
			return;
		}

		const auto peer = item->history()->peer;

		session->api().request(MTPmessages_GetRichMessage(
			peer->input(),
			MTP_int(itemId.msg)
		)).done([=](const MTPmessages_Messages &result)
		{
			if (cancelled()) {
				latch->countDown();
				return;
			}
			auto full = std::shared_ptr<const Iv::RichPage>();
			const auto process = [&](const auto &data)
			{
				session->data().processUsers(data.vusers());
				session->data().processChats(data.vchats());
				peer->processTopics(data.vtopics());
				for (const auto &message : data.vmessages().v) {
					if (message.type() != mtpc_message) {
						continue;
					}
					const auto &fields = message.c_message();
					if (MsgId(fields.vid().v) != itemId.msg) {
						continue;
					}
					if (const auto richMessage = fields.vrich_message()) {
						full = Iv::ParseRichPage(session, *richMessage);
					}
					break;
				}
			};
			result.match([](const MTPDmessages_messagesNotModified &)
						 {
						 },
						 [&](const MTPDmessages_channelMessages &data)
						 {
							 process(data);
							 if (const auto channel = peer->asChannel()) {
								 channel->ptsReceived(data.vpts().v);
							 }
						 },
						 [&](const auto &data)
						 {
							 process(data);
						 });
			if (full) {
				if (const auto current = session->data().message(itemId)) {
					current->setFullRichPage(full);
				}
				*resolved = full;
			}
			latch->countDown();
		}).fail([=](const MTP::Error &)
		{
			latch->countDown();
		}).send();
	});

	const auto ready = WaitForDownload(*latch, std::chrono::minutes(1), cancelled);
	return (ready == DownloadWaitResult::Completed && !cancelled()) ? *resolved : nullptr;
}

bool sendRichMessageSync(
		not_null<Main::Session*> session,
		const MTPInputRichMessage &richMessage,
		const Api::SendAction &action,
		const Fn<bool()> &cancelled) {
	const auto sent = std::make_shared<bool>(false);
	auto latch = std::make_shared<TimedCountDownLatch>(1);

	crl::on_main([=]
	{
		if (cancelled()) {
			return;
		}
		auto sending = action;
		sending.options.scheduled = 0;
		sending.options.scheduleRepeatPeriod = 0;
		sending.options.suggest = {};
		sending.options.effectId = 0;
		StripEphemeralReply(sending);
		applyGhostScheduling(session, sending.options);

		const auto peer = sending.history->peer;
		const auto starsPaid = std::min(
			peer->starsPerMessageChecked(),
			sending.options.starsApproved);

		using Flag = MTPmessages_SendMessage::Flag;
		auto sendFlags = MTPmessages_SendMessage::Flags(0)
			| Flag::f_rich_message;
		if (sending.replyTo) {
			sendFlags |= Flag::f_reply_to;
		}
		if (ShouldSendSilent(peer, sending.options)) {
			sendFlags |= Flag::f_silent;
		}
		if (sending.options.scheduled) {
			sendFlags |= Flag::f_schedule_date;
		}
		if (sending.options.sendAs) {
			sendFlags |= Flag::f_send_as;
		}
		if (starsPaid) {
			sendFlags |= Flag::f_allow_paid_stars;
		}

		session->api().request(MTPmessages_SendMessage(
			MTP_flags(sendFlags),
			peer->input(),
			sending.mtpReplyTo(),
			MTP_string(QString()),
			MTP_long(base::RandomValue<uint64>()),
			MTPReplyMarkup(),
			MTPVector<MTPMessageEntity>(),
			MTP_int(sending.options.scheduled),
			MTP_int(0), // schedule_repeat_period
			(sending.options.sendAs
				? sending.options.sendAs->input()
				: MTP_inputPeerEmpty()),
			MTPInputQuickReplyShortcut(),
			MTP_long(0), // effect
			MTP_long(starsPaid),
			Api::SuggestToMTP(sending.options.suggest),
			richMessage
		)).done([=](const MTPUpdates &result)
		{
			session->api().applyUpdates(result);
			*sent = true;
			latch->countDown();
		}).fail([=](const MTP::Error &error)
		{
			LOG(("AyuForward: rich message send failed: %1").arg(error.type()));
			latch->countDown();
		}).send();
	});

	const auto ready = WaitForDownload(*latch, std::chrono::minutes(2), cancelled);
	// A late confirmation may still arrive. Never send a second, plain-text
	// copy when delivery of the rich one is unknown.
	return ready != DownloadWaitResult::Completed || *sent;
}

} // namespace AyuSync
