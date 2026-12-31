// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/forward/ayu_forward.h"

#include "apiwrap.h"
#include "lang_auto.h"
#include "ayu/features/forward/ayu_forward_rich.h"
#include "ayu/features/forward/ayu_sync.h"
#include "ayu/utils/telegram_helpers.h"
#include "base/random.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_document.h"
#include "data/data_peer.h"
#include "data/data_photo.h"
#include "data/data_session.h"
#include "history/history_item.h"
#include "storage/localimageloader.h"
#include "storage/storage_account.h"
#include "storage/storage_media_prepare.h"
#include "styles/style_boxes.h"
#include "ui/chat/attach/attach_prepare.h"
#include "ui/text/text_utilities.h"

#include <atomic>
#include <unordered_map>

namespace AyuForward {

namespace {

struct Progress {
	enum class Phase { Preparing, Downloading, Sending, Finished };

	Phase phase = Phase::Preparing;
	int totalChunks = 0;
	int currentChunk = 0;
	int totalMessages = 0;
	int sentMessages = 0;
};

using Phase = Progress::Phase;

struct ForwardJob {
	PeerId peer;
	Progress progress;
	std::atomic<bool> cancelled = false;
};

using Job = std::shared_ptr<ForwardJob>;

// The registry and published progress belong to the UI thread. A worker
// only reads the cancellation bit and posts immutable progress snapshots.
std::unordered_map<const Main::Session*, std::vector<Job>> Jobs;

[[nodiscard]] Job Find(const Main::Session &session, PeerId id) {
	const auto i = Jobs.find(&session);
	if (i != Jobs.end()) {
		for (const auto &job : i->second) {
			if (job->peer == id && !job->cancelled && job->progress.totalChunks) {
				return job;
			}
		}
	}
	return nullptr;
}

[[nodiscard]] Job Register(not_null<Main::Session*> session, PeerId id) {
	auto [i, inserted] = Jobs.try_emplace(session.get());
	if (inserted) {
		session->lifetime().add([session] {
			for (const auto &job : Jobs.at(session.get())) {
				job->cancelled = true;
			}
			Jobs.erase(session.get());
		});
	}
	auto job = std::make_shared<ForwardJob>();
	job->peer = id;
	i->second.push_back(job);
	return job;
}

void Publish(not_null<Main::Session*> session, const Job &job, Progress snapshot) {
	crl::on_main([=] {
		if (job->cancelled) {
			return;
		}
		if (snapshot.phase == Phase::Finished) {
			job->cancelled = true;
			std::erase(Jobs.at(session.get()), job);
		} else {
			job->progress = snapshot;
		}
		session->changes().peerUpdated(
			session->data().peer(job->peer),
			Data::PeerUpdate::Flag::Rights);
	});
}

} // namespace

bool isForwarding(const PeerId &id, const Main::Session &session) {
	return Find(session, id) != nullptr;
}

void cancelForward(const PeerId &id, const Main::Session &session) {
	if (const auto job = Find(session, id)) {
		job->cancelled = true;
		std::erase(Jobs.at(&session), job);
		session.changes().peerUpdated(session.data().peer(id), Data::PeerUpdate::Flag::Rights);
	}
}

std::pair<QString, QString> stateName(const PeerId &id, const Main::Session &session) {
	const auto job = Find(session, id);
	if (!job) {
		return {};
	}
	const auto &state = job->progress;
	if (state.phase == Phase::Downloading) {
		return { tr::ayu_AyuForwardStatusLoadingMedia(tr::now), QString() };
	}
	auto part = tr::ayu_AyuForwardStatusSentCount(
		tr::now,
		lt_count1, QString::number(state.sentMessages),
		lt_count2, QString::number(state.totalMessages));
	if (state.totalChunks > 1) {
		part += u" • "_q + tr::ayu_AyuForwardStatusChunkCount(
			tr::now,
			lt_count1, QString::number(state.currentChunk + 1),
			lt_count2, QString::number(state.totalChunks));
	}
	return {
		(state.phase == Phase::Preparing)
			? tr::ayu_AyuForwardStatusPreparing(tr::now)
			: tr::ayu_AyuForwardStatusForwarding(tr::now),
		std::move(part),
	};
}

static Ui::PreparedList prepareMedia(
		not_null<Main::Session*> session,
		const std::vector<AyuSync::ForwardItem> &items,
		int &i,
		std::vector<const AyuSync::ForwardItem*> &groupMedia,
		const AyuSync::DocumentPaths &documentPaths,
		const Fn<bool()> &cancelled) {
	auto list = Ui::PreparedList();
	const auto append = [&](const AyuSync::ForwardItem &media) {
		auto path = QString();
		const auto document = media.document;
		if (document) {
			const auto j = documentPaths.find(document);
			if (j != documentPaths.end()) {
				path = j->second;
			}
		} else if (const auto photo = media.photo) {
			path = AyuSync::filePath(session, photo);
		}
		auto prepared = Ui::PreparedFile(path);
		if (prepared.path.isEmpty()) {
			return;
		}
		if (document) {
			prepared.displayName = AyuSync::documentFileName(document);
		}
		Storage::PrepareDetails(prepared, st::sendMediaPreviewSize, PhotoSideLimit());
		groupMedia.push_back(&media);
		list.files.emplace_back(std::move(prepared));
	};

	const auto groupId = items[i].groupId;
	append(items[i]);
	while (groupId && !cancelled() && i + 1 < int(items.size())
			&& items[i + 1].groupId == groupId && items[i + 1].hasMedia()) {
		append(items[++i]);
	}
	return list;
}

void sendMedia(
	not_null<Main::Session*> session,
	const std::shared_ptr<Ui::PreparedBundle> &bundle,
	DocumentData *document,
	Api::MessageToSend &&message,
	bool sendImagesAsPhotos,
	const Fn<bool()> &cancelled) {
	if (cancelled() || !bundle || bundle->groups.empty()) {
		return;
	}
	if (document && document->sticker()) {
		AyuSync::sendStickerSync(session, std::move(message), document, cancelled);
		return;
	}

	auto mediaType = [&]
	{
		if (document) {
			if (document->isVoiceMessage()) {
				return SendMediaType::Audio;
			} else if (document->isVideoMessage()) {
				return SendMediaType::Round;
			} else if (document->isVideoFile() || document->isGifv()) {
				// to send video as video need to pass it as 'photo'
				// ref: `void HistoryWidget::sendingFilesConfirmed`
				return SendMediaType::Photo;
			}
			return SendMediaType::File;
		}
		return SendMediaType::Photo;
	}();

	if (mediaType == SendMediaType::Round || mediaType == SendMediaType::Audio) {
		const auto &files = bundle->groups.front().list.files;
		if (files.empty()) {
			return;
		}
		const auto path = files.front().path;

		QFile file(path);
		if (!file.open(QIODevice::ReadOnly)) {
			LOG(("Failed to open file for forward: %1").arg(file.errorString()));
			return;
		}
		const auto expected = document->size;
		const auto data = file.readAll();
		if (cancelled()) {
			return;
		}
		if (file.error() != QFileDevice::NoError
			|| data.isEmpty()
			|| data.size() != expected) {
			LOG(("Incomplete voice or video message while forwarding."));
			return;
		}
		file.close();
		AyuSync::sendVoiceSync(session, data, document, std::move(message), cancelled);
		return;
	}

	// workaround for media albums consisting of video and photos
	if (sendImagesAsPhotos) {
		mediaType = SendMediaType::Photo;
	}

	for (auto &group : bundle->groups) {
		if (cancelled()) {
			return;
		}
		AyuSync::sendDocumentSync(
			session,
			group,
			mediaType,
			std::move(message.textWithTags),
			message.action,
			cancelled);
	}
}

bool isAyuForwardNeeded(const std::vector<not_null<HistoryItem*>> &items) {
	const auto needAyuForward = [&](const auto &item)
	{
		return isAyuForwardNeeded(item);
	};
	return std::ranges::any_of(items, needAyuForward);
}

bool isAyuForwardNeeded(not_null<HistoryItem*> item) {
	if (item->isDeleted() || item->isAyuNoForwards() || (item->media() && item->media()->ttlSeconds())) {
		return true;
	}
	return false;
}

bool isFullAyuForwardNeeded(not_null<HistoryItem*> item) {
	return item->from()->isAyuNoForwards() || item->history()->peer->isAyuNoForwards();
}

namespace {

struct ForwardChunk {
	bool custom = false;
	MessageIdsList ids;
	std::vector<AyuSync::ForwardItem> items;
};

void SendChunk(
		not_null<Main::Session*> session,
		const Api::SendAction &action,
		const std::vector<AyuSync::ForwardItem> &items,
		Data::ForwardOptions options,
		const Job &job,
		Progress &progress) {
	const auto slowmode = action.history->peer->slowmodeApplied();
	const auto cancelled = [job] { return job->cancelled.load(); };
	const auto publish = [&](Phase phase) {
		progress.phase = phase;
		Publish(session, job, progress);
	};

	auto documentPaths = AyuSync::DocumentPaths();
	if (std::any_of(items.begin(), items.end(), [](const auto &item) {
			return item.hasMedia();
		})) {
		publish(Phase::Downloading);
		documentPaths = AyuSync::loadDocuments(session, items, cancelled);
	}
	if (cancelled()) {
		return;
	}

	publish(Phase::Sending);

	for (int i = 0; i < items.size(); i++) {
		const auto &item = items[i];

		if (cancelled()) {
			return;
		}
		const auto updateProgress = gsl::finally([&] {
			if (cancelled()) {
				return;
			}
			progress.sentMessages = i + 1;
			publish(Phase::Sending);
		});

		if (item.rich) {
			publish(Phase::Downloading);

			const auto sent = forwardRichMessage(session, item.id, action, cancelled);

			if (cancelled()) {
				return;
			}

			publish(Phase::Sending);

			if (sent) {
				continue;
			}
		}

		if (item.text.empty() && !item.hasMedia()) {
			continue;
		}

		auto message = Api::MessageToSend(action);
		message.action.options.invertCaption = item.invert;
		message.action.options.scheduled = 0;
		message.action.options.suggest = {};
		message.action.options.effectId = 0;
		message.action.replaceMediaOf = 0;

		// Dropping captions must not also drop standalone text in a mixed selection.
		if (!item.hasMedia() || options != Data::ForwardOptions::NoNamesAndCaptions) {
			message.textWithTags = item.text;
		}
		if (!item.hasMedia()) {
			AyuSync::sendMessageSync(session, std::move(message), cancelled);
		} else {
			std::vector<const AyuSync::ForwardItem*> groupMedia;
			auto preparedMedia = prepareMedia(
				session,
				items,
				i,
				groupMedia,
				documentPaths,
				cancelled);

			if (cancelled()) {
				return;
			}

			// remove not finished files
			for (auto j = int(preparedMedia.files.size()); j != 0;) {
				--j;
				const auto &file = preparedMedia.files[j];

				const auto fileInfo = QFileInfo(file.path);
				const auto photo = groupMedia[j]->photo;
				const auto document = groupMedia[j]->document;
				const auto incompletePhoto = photo
					&& (!fileInfo.isFile()
						|| fileInfo.size()
							< photo->imageByteSize(Data::PhotoSize::Large));
				const auto incompleteDocument = document
					&& (!fileInfo.isFile()
						|| fileInfo.size() != document->size);
				if (incompletePhoto || incompleteDocument) {
					preparedMedia.files.erase(preparedMedia.files.begin() + j);
					groupMedia.erase(groupMedia.begin() + j);
				}
			}

			if (preparedMedia.files.empty()) {
				if (!message.textWithTags.empty()) {
					AyuSync::sendMessageSync(session, std::move(message), cancelled);
				}
				continue;
			}

			auto way = Ui::SendFilesWay();
			way.setGroupFiles(true);
			way.setSendImagesAsPhotos(false);
			for (const auto &groupItem : groupMedia) {
				if (groupItem->photo) {
					way.setSendImagesAsPhotos(true);
					break;
				}
			}

			auto groups = Ui::DivideByGroups(
				std::move(preparedMedia),
				way,
				slowmode);

			auto bundle = Ui::PrepareFilesBundle(
				std::move(groups),
				way,
				false);
			sendMedia(
				session,
				bundle,
				groupMedia.front()->document,
				std::move(message),
				way.sendImagesAsPhotos(),
				cancelled);
		}
		// if there are grouped messages
		// "i" is incremented in prepareMedia
	}
}

} // namespace

void forwardMessages(
		not_null<Main::Session*> session,
		const std::vector<Api::SendAction> &actions,
		bool allCustom,
		const Data::ResolvedForwardDraft &draft) {
	if (draft.items.empty() || actions.empty()) {
		return;
	}
	auto chunks = std::vector<ForwardChunk>();
	for (const auto &item : draft.items) {
		const auto custom = allCustom || isAyuForwardNeeded(item);
		if (chunks.empty() || chunks.back().custom != custom) {
			chunks.push_back({ .custom = custom });
		}
		if (!custom) {
			chunks.back().ids.push_back(item->fullId());
			continue;
		}
		const auto media = item->media();
		const auto downloadable = mediaDownloadable(media);
		chunks.back().items.push_back({
			.id = item->fullId(),
			.groupId = item->groupId(),
			.text = extractText(item),
			.document = downloadable ? media->document() : nullptr,
			.photo = downloadable ? media->photo() : nullptr,
			.rich = (item->richPage() != nullptr),
			.invert = item->invertMedia(),
		});
	}

	auto jobs = std::vector<Job>();
	jobs.reserve(actions.size());
	for (const auto &action : actions) {
		action.history->setForwardDraft(
			action.replyTo.topicRootId,
			action.replyTo.monoforumPeerId,
			{});
		jobs.push_back(Register(session, action.history->peer->id));
	}
	crl::async([=, chunks = std::move(chunks), jobs = std::move(jobs), options = draft.options] {
		for (auto i = size_t(0); i < actions.size(); ++i) {
			const auto &job = jobs[i];
			const auto &action = actions[i];
			auto progress = Progress{ .totalChunks = int(chunks.size()) };
			const auto cancelled = [job] { return job->cancelled.load(); };
			for (const auto &chunk : chunks) {
				if (cancelled()) {
					break;
				}
				progress.totalMessages = int(chunk.custom ? chunk.items.size() : chunk.ids.size());
				progress.sentMessages = 0;
				if (chunk.custom) {
					SendChunk(session, action, chunk.items, options, job, progress);
				} else {
					progress.phase = Phase::Sending;
					Publish(session, job, progress);
					AyuSync::forwardMessagesSync(
						session, chunk.ids, action, options, cancelled);
				}
				++progress.currentChunk;
			}
			progress.phase = Phase::Finished;
			Publish(session, job, progress);
		}
	});
}

} // namespace AyuForward
