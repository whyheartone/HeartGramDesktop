#include "extera/extera_plugins.h"

#pragma push_macro("slots")
#undef slots
#include <Python.h>
#pragma pop_macro("slots")

#include "api/api_common.h"
#include "ayu/ayu_settings.h"
#include "apiwrap.h"
#include "base/call_delayed.h"
#include "api/api_toggling_media.h"
#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_chat_participant_status.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "data/stickers/data_custom_emoji.h"
#include "history/history_item_helpers.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_media_types.h"
#include "data/data_photo.h"
#include "data/data_photo_media.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "storage/file_download.h"
#include "storage/storage_media_prepare.h"
#include "storage/localimageloader.h"
#include "data/data_file_origin.h"
#include "ui/chat/attach/attach_prepare.h"
#include "styles/style_boxes.h"
#include "extera/extera_config.h"
#include "extera/extera_runtime.h"
#include "ayu/features/project_badges/project_badges.h"
#include "history/history.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "settings.h"
#include "ui/basic_click_handlers.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_entity.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"

#include <QtCore/QDir>
#include <QtCore/QBuffer>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>
#include <QtCore/QTemporaryDir>

#include <limits>
#include <windows.h>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>

namespace Extera::Plugins {
namespace {

struct State {
	bool started = false;
	int markerGeneration = 0;
	rpl::lifetime lifetime;
	bool available = false;
	QString error;
	PyThreadState *mainThread = nullptr;
	PyObject *dispatch = nullptr;
	rpl::event_stream<> listChanges;
	rpl::event_stream<QString> settingsChanges;
};

State &Instance() {
	static auto result = State();
	return result;
}

bool BypassFlag = false;
std::atomic<int64> CurrentDialog = 0;
std::atomic<uint64> Subscriptions = 0;
constexpr auto kMaskBits = uint64(0xFF);

void SetSubscriptions(uint64 mask) {
	const auto generation = (Subscriptions.load() & ~kMaskBits) + kMaskBits + 1;
	Subscriptions.store(generation | (mask & kMaskBits));
}

class Gil final {
public:
	Gil() : _state(PyGILState_Ensure()) {
	}
	~Gil() {
		PyGILState_Release(_state);
	}

private:
	PyGILState_STATE _state;

};

[[nodiscard]] QString RuntimePath() {
	return cExeDir() + u"python/"_q;
}

[[nodiscard]] QString DataPath() {
	return cWorkingDir() + u"tdata/plugins/"_q;
}

[[nodiscard]] QString StartMarkerPath() {
	return DataPath() + u"starting.lock"_q;
}

void WatchPluginStartup(bool paused) {
	const auto generation = ++Instance().markerGeneration;
	if (paused) {
		QFile::remove(StartMarkerPath());
		return;
	}
	auto marker = QFile(StartMarkerPath());
	if (marker.open(QIODevice::WriteOnly)) {
		marker.write("1");
	}
	base::call_delayed(30000, [=] {
		if (Instance().markerGeneration == generation) {
			QFile::remove(StartMarkerPath());
		}
	});
}

void ShowAutoSafeModeBox() {
	base::call_delayed(3000, [] {
		if (!Extera::Bool(u"plugins_safe_mode"_q)) {
			return;
		}
		const auto window = Core::App().activePrimaryWindow();
		const auto controller = window ? window->sessionController() : nullptr;
		if (!controller) {
			return;
		}
		controller->show(Ui::MakeConfirmBox({
			.text = tr::lng_extera_safe_mode_auto(),
			.confirmed = [=](Fn<void()> close) {
				close();
				UrlClickHandler::Open(u"tg://settings/heartgram/plugins"_q);
			},
			.confirmText = tr::lng_extera_safe_mode_open(),
			.title = tr::lng_extera_safe_mode_title(),
		}));
	});
}

[[nodiscard]] QString FromPy(PyObject *object) {
	if (!object || !PyUnicode_Check(object)) {
		return QString();
	}
	Py_ssize_t size = 0;
	const auto data = PyUnicode_AsUTF8AndSize(object, &size);
	return data ? QString::fromUtf8(data, int(size)) : QString();
}

[[nodiscard]] Window::SessionController *ActiveController() {
	if (const auto window = Core::App().activePrimaryWindow()) {
		return window->sessionController();
	}
	return nullptr;
}

void ShowToast(const QString &text) {
	if (const auto controller = ActiveController()) {
		controller->showToast(text);
	}
}

[[nodiscard]] int AccountIndex(not_null<Main::Session*> session) {
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (account->maybeSession() == session.get()) {
			return index;
		}
	}
	return -1;
}

// A plugin may finish rendering after the user switches accounts.
[[nodiscard]] Main::Session *SendSession(int account) {
	if (!Instance().started || Extera::Bool(u"plugins_safe_mode"_q)) {
		return nullptr;
	}
	const auto controller = ActiveController();
	if (!controller) {
		return nullptr;
	}
	const auto session = &controller->session();
	if (account >= 0 && AccountIndex(session) != account) {
		ShowToast(tr::lng_extera_plugins_no_chat(tr::now));
		return nullptr;
	}
	return session;
}

[[nodiscard]] PeerData *ResolveDialog(
		not_null<Main::Session*> session,
		int64 dialogId) {
	const auto owner = &session->data();
	if (dialogId > 0) {
		return owner->peerLoaded(peerFromUser(UserId(dialogId)));
	} else if (dialogId < 0) {
		const auto bare = BareId(-dialogId);
		if (const auto channel = owner->peerLoaded(
				peerFromChannel(ChannelId(bare)))) {
			return channel;
		}
		return owner->peerLoaded(peerFromChat(ChatId(bare)));
	}
	return nullptr;
}

[[nodiscard]] EntitiesInText ParseEntities(
		const QJsonArray &array,
		const QString &text) {
	auto result = EntitiesInText();
	for (const auto &value : array) {
		const auto entry = value.toArray();
		if (entry.size() < 3) {
			continue;
		}
		const auto kind = entry[0].toString();
		const auto offset = entry[1].toInt();
		const auto length = entry[2].toInt();
		if (offset < 0 || length <= 0 || offset > text.size()
			|| length > text.size() - offset
			|| text.at(offset).isLowSurrogate()
			|| text.at(offset + length - 1).isHighSurrogate()) {
			continue;
		}
		auto data = (entry.size() > 3) ? entry[3].toString() : QString();
		const auto type = (kind == u"bold"_q)
			? EntityType::Bold
			: (kind == u"italic"_q)
			? EntityType::Italic
			: (kind == u"underline"_q)
			? EntityType::Underline
			: (kind == u"strike"_q)
			? EntityType::StrikeOut
			: (kind == u"code"_q)
			? EntityType::Code
			: (kind == u"pre"_q)
			? EntityType::Pre
			: (kind == u"blockquote"_q || kind == u"blockquote_collapsed"_q)
			? EntityType::Blockquote
			: (kind == u"spoiler"_q)
			? EntityType::Spoiler
			: (kind == u"url"_q)
			? EntityType::CustomUrl
			: (kind == u"custom_emoji"_q)
			? EntityType::CustomEmoji
			: EntityType::Invalid;
		if (type == EntityType::CustomEmoji) {
			const auto id = data.toULongLong();
			if (!id) {
				continue;
			}
			data = Data::SerializeCustomEmojiId(id);
		} else if (type == EntityType::Blockquote) {
			data = (kind == u"blockquote_collapsed"_q) ? u"1"_q : QString();
		}
		if (type != EntityType::Invalid) {
			result.push_back({ type, offset, length, data });
		}
	}
	return result;
}

[[nodiscard]] QJsonArray EntitiesForPlugin(const EntitiesInText &entities) {
	auto result = QJsonArray();
	for (const auto &entity : entities) {
		auto kind = QString();
		auto data = QString();
		switch (entity.type()) {
		case EntityType::Bold: kind = u"bold"_q; break;
		case EntityType::Italic: kind = u"italic"_q; break;
		case EntityType::Underline: kind = u"underline"_q; break;
		case EntityType::StrikeOut: kind = u"strike"_q; break;
		case EntityType::Code: kind = u"code"_q; break;
		case EntityType::Spoiler: kind = u"spoiler"_q; break;
		case EntityType::Pre:
			kind = u"pre"_q;
			data = entity.data();
			break;
		case EntityType::CustomUrl:
			kind = u"url"_q;
			data = entity.data();
			break;
		case EntityType::Blockquote:
			kind = entity.data().isEmpty() ? u"blockquote"_q : u"blockquote_collapsed"_q;
			break;
		case EntityType::CustomEmoji: {
			const auto id = Data::ParseCustomEmojiData(entity.data());
			if (!id) {
				continue;
			}
			kind = u"custom_emoji"_q;
			data = QString::number(id);
		} break;
		default: continue;
		}
		result.append(QJsonArray{ kind, entity.offset(), entity.length(), data });
	}
	return result;
}


void ConfigurePluginSend(Api::SendAction &action, bool silent, int scheduled) {
	// A reply can arrive well after its command was consumed. Leave any
	// new draft, reply and link the user has since composed alone.
	action.clearDraft = false;
	action.options.skipComposerCleanup = true;
	action.options.scheduled = scheduled;
	if (silent) {
		// ShouldSendSilent inverts the option when ghost mode does so too.
		action.options.silent = !AyuSettings::ghost(
			&action.history->session()).shouldSendWithoutSound();
	}
}

void SendFromPlugin(
		int64 dialogId,
		const QString &text,
		const QString &entities,
		int64 replyTo,
		int account,
		int64 topic,
		bool silent,
		bool noWebpage,
		int scheduled) {
	const auto session = SendSession(account);
	if (!session) {
		return;
	}
	const auto peer = ResolveDialog(session, dialogId);
	if (!peer) {
		ShowToast(tr::lng_extera_plugins_no_chat(tr::now));
		return;
	}
	const auto history = session->data().history(peer);
	auto message = Api::MessageToSend(Api::SendAction(history));
	ConfigurePluginSend(message.action, silent, scheduled);
	message.webPage.removed = noWebpage;
	auto parsed = TextWithEntities{ text, ParseEntities(
		QJsonDocument::fromJson(entities.toUtf8()).array(), text) };
	message.textWithTags = TextWithTags{
		parsed.text,
		TextUtilities::ConvertEntitiesToTextTags(parsed.entities),
	};
	if (replyTo > 0) {
		message.action.replyTo.messageId = FullMsgId(peer->id, MsgId(replyTo));
	}
	if (topic > 0) {
		message.action.replyTo.topicRootId = MsgId(topic);
	}
	BypassFlag = true;
	session->api().sendMessage(std::move(message));
	BypassFlag = false;
}

base::flat_set<QString> &PluginSentNames() {
	static auto result = base::flat_set<QString>();
	return result;
}

// The server puts every GIF a user sends into their saved GIFs: take the
// ones that plugins made (petpet, demotiv) back out once they are sent.
void KeepPluginGifsOutOfSaved(not_null<Main::Session*> session) {
	static auto lifetime = rpl::lifetime();
	static auto hooked = (Main::Session*)nullptr;
	if (hooked == session.get()) {
		return;
	}
	hooked = session.get();
	lifetime.destroy();
	session->data().itemIdChanged(
	) | rpl::on_next([=](const Data::Session::IdChange &change) {
		const auto item = session->data().message(change.newId);
		const auto media = item ? item->media() : nullptr;
		const auto document = media ? media->document() : nullptr;
		if (!document
			|| !(document->isGifv() || document->isAnimation())
			|| !SentByPlugin(document->filename())) {
			return;
		}
		const auto unsave = [=] {
			if (const auto controller = ActiveController()) {
				Api::ToggleSavedGif(
					controller->uiShow(),
					document,
					change.newId,
					false);
			}
		};
		unsave();
		base::call_delayed(4000, session, unsave);
		base::call_delayed(15000, session, unsave);
	}, lifetime);
}

const QTemporaryDir &UploadDirectory() {
	static const auto result = QTemporaryDir();
	return result;
}

// Keep converted clips alive until the uploader releases them. Never
// assume ownership of a plugin's input or another file next to it.
std::shared_ptr<const QString> TemporaryUpload(const QString &path) {
	const auto &directory = UploadDirectory();
	const auto file = QFileInfo(path);
	if (!directory.isValid() || file.absolutePath() != directory.path()
		|| !file.fileName().startsWith(u"hg_gif_"_q)) {
		return nullptr;
	}
	return std::shared_ptr<const QString>(
		new QString(path),
		[](const QString *temporary) {
			QFile::remove(*temporary);
			delete temporary;
		});
}

void SendFileFromPlugin(
		int64 dialogId,
		const QString &path,
		int64 replyTo,
		bool asDocument,
		const QString &caption,
		const QString &entities,
		int account,
		int64 topic,
		bool silent,
		bool spoiler,
		int scheduled) {
	auto temporary = TemporaryUpload(path);
	const auto session = SendSession(account);
	if (!session) {
		return;
	}
	KeepPluginGifsOutOfSaved(session);
	const auto peer = ResolveDialog(session, dialogId);
	if (!peer) {
		ShowToast(tr::lng_extera_plugins_no_chat(tr::now));
		return;
	}
	auto list = Storage::PrepareMediaList(
		QStringList{ path },
		st::sendMediaPreviewSize,
		session->premium());
	if (list.error != Ui::PreparedList::Error::None || list.files.empty()) {
		ShowToast(tr::lng_extera_plugins_bad_file(tr::now));
		return;
	}
	if (temporary) {
		list.files.front().temporaryPath = std::move(temporary);
	}
	if (PluginSentNames().size() > 200) {
		PluginSentNames().clear();
	}
	PluginSentNames().emplace(QFileInfo(path).completeBaseName().toLower());
	auto action = Api::SendAction(session->data().history(peer));
	ConfigurePluginSend(action, silent, scheduled);
	list.files.front().spoiler = spoiler;
	if (replyTo > 0) {
		action.replyTo.messageId = FullMsgId(peer->id, MsgId(replyTo));
	}
	if (topic > 0) {
		action.replyTo.topicRootId = MsgId(topic);
	}
	if (!caption.isEmpty()) {
		list.files.front().caption = TextWithTags{
			caption,
			TextUtilities::ConvertEntitiesToTextTags(ParseEntities(
				QJsonDocument::fromJson(entities.toUtf8()).array(), caption)),
		};
	}
	session->api().sendFiles(
		std::move(list),
		(asDocument && !path.endsWith(u".gif"_q, Qt::CaseInsensitive))
			? SendMediaType::File
			: SendMediaType::Photo,
		nullptr,
		action);
}

struct MediaExport {
	std::shared_ptr<Data::PhotoMedia> photo;
	std::shared_ptr<Data::DocumentMedia> document;
	DocumentData *documentData = nullptr;
	QString path;
	rpl::lifetime lifetime;
};

base::flat_map<QString, std::shared_ptr<MediaExport>> &MediaExports() {
	static auto result = base::flat_map<QString, std::shared_ptr<MediaExport>>();
	return result;
}

[[nodiscard]] QString MediaDir() {
	return cWorkingDir() + u"tdata/plugins/media/"_q;
}

// Written to a ".part" file and renamed, so a plugin polling for the path
// never reads it half-written.
bool TryWriteMedia(const MediaExport &data) {
	auto bytes = QByteArray();
	if (data.photo) {
		if (!data.photo->loaded()) {
			return false;
		}
		bytes = data.photo->imageBytes(Data::PhotoSize::Large);
		if (bytes.isEmpty()) {
			if (const auto image = data.photo->image(Data::PhotoSize::Large)) {
				auto buffer = QBuffer(&bytes);
				image->original().save(&buffer, "JPG", 95);
			}
		}
	} else if (data.document) {
		if (!data.document->loaded()) {
			return false;
		}
		bytes = data.document->bytes();
		if (bytes.isEmpty() && data.documentData) {
			auto file = QFile(data.documentData->filepath(true));
			if (file.open(QIODevice::ReadOnly)) {
				bytes = file.readAll();
			}
		}
	}
	if (bytes.isEmpty()) {
		return false;
	}
	const auto part = data.path + u".part"_q;
	auto file = QFile(part);
	if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
		return false;
	}
	file.close();
	QFile::remove(data.path);
	return QFile::rename(part, data.path);
}

[[nodiscard]] QJsonObject ExportReplyMedia(
		not_null<History*> history,
		MsgId replyTo,
		bool exportFile) {
	const auto item = history->owner().message(history->peer->id, replyTo);
	const auto media = item ? item->media() : nullptr;
	if (!media) {
		return {};
	}
	auto result = QJsonObject{ { u"msg_id"_q, double(replyTo.bare) } };
	const auto photo = media->photo();
	const auto document = photo ? nullptr : media->document();
	auto ext = QString();
	auto mediaId = uint64(0);
	if (photo) {
		mediaId = photo->id;
		result.insert(u"id"_q, QString::number(mediaId));
		result.insert(u"type"_q, u"photo"_q);
		result.insert(u"mime"_q, u"image/jpeg"_q);
		result.insert(u"w"_q, photo->width());
		result.insert(u"h"_q, photo->height());
		ext = u"jpg"_q;
	} else if (document) {
		mediaId = document->id;
		const auto sticker = document->sticker();
		const auto type = sticker
			? (sticker->isLottie()
				? u"sticker_animated"_q
				: sticker->isWebm()
				? u"sticker_video"_q
				: u"sticker_static"_q)
			: document->isVoiceMessage()
			? u"voice"_q
			: document->isVideoMessage()
			? u"round_video"_q
			: document->isSong()
			? u"audio"_q
			: document->isAnimation()
			? u"gif"_q
			: document->isVideoFile()
			? u"video"_q
			: u"document"_q;
		const auto mime = document->mimeString();
		result.insert(u"type"_q, type);
		result.insert(u"id"_q, QString::number(mediaId));
		result.insert(u"size"_q, double(document->size));
		if (const auto song = document->song()) {
			result.insert(u"title"_q, song->title);
			result.insert(u"performer"_q, song->performer);
		}
		if (sticker) {
			result.insert(u"alt"_q, sticker->alt);
		}
		if (sticker && sticker->set) {
			result.insert(u"set_id"_q, QString::number(sticker->set.id));
			result.insert(u"set_hash"_q, QString::number(sticker->set.accessHash));
			result.insert(u"set_name"_q, sticker->set.shortName);
		}
		result.insert(u"mime"_q, mime);
		result.insert(u"file_name"_q, document->filename());
		result.insert(u"w"_q, document->dimensions.width());
		result.insert(u"h"_q, document->dimensions.height());
		result.insert(u"duration_ms"_q, double(document->duration()));
		ext = (sticker && sticker->isLottie())
			? u"tgs"_q
			: (sticker && sticker->isWebm())
			? u"webm"_q
			: sticker
			? u"webp"_q
			: QFileInfo(document->filename()).suffix();
		if (ext.isEmpty()) {
			ext = (mime == u"video/mp4"_q) ? u"mp4"_q : u"bin"_q;
		}
		if (document->size > Storage::kMaxFileInMemory) {
			// Saved with no file name it would have to sit in memory:
			// too big, so a plugin gets the description without the file.
			result.insert(u"too_big"_q, true);
			return result;
		}
	} else {
		return {};
	}
	if (!exportFile || item->isEphemeral() || item->ttlDestroyAt() || !item->allowsForward()) {
		return result;
	}
	// Message IDs repeat across accounts and media can be replaced by edits.
	const auto path = MediaDir() + u"%1_%2_%3_%4.%5"_q
		.arg(AccountIndex(&history->session()))
		.arg(history->peer->id.value)
		.arg(replyTo.bare)
		.arg(mediaId)
		.arg(ext);
	result.insert(u"path"_q, path);
	if (MediaExports().contains(path) || QFileInfo(path).size() > 0) {
		return result;
	}
	QDir().mkpath(MediaDir());
	const auto data = std::make_shared<MediaExport>();
	data->path = path;
	if (photo) {
		data->photo = photo->createMediaView();
		data->photo->wanted(Data::PhotoSize::Large, Data::FileOrigin(item->fullId()));
	} else {
		data->documentData = document;
		data->document = document->createMediaView();
		document->save(Data::FileOrigin(item->fullId()), QString());
	}
	if (TryWriteMedia(*data)) {
		return result;
	}
	MediaExports()[path] = data;
	// A completed export can release its decoded media immediately. An old
	// timeout must not remove a later download of the same attachment.
	const auto weak = std::weak_ptr<MediaExport>(data);
	const auto finish = [weak] {
		crl::on_main([weak] {
			if (const auto pending = weak.lock()) {
				pending->lifetime.destroy();
				MediaExports().remove(pending->path);
			}
		});
	};
	history->session().downloaderTaskFinished(
	) | rpl::on_next([weak, finish] {
		if (const auto pending = weak.lock(); pending && TryWriteMedia(*pending)) {
			finish();
		}
	}, data->lifetime);
	base::call_delayed(120 * crl::time(1000), finish);
	return result;
}

void ShowAlert(const QString &payload) {
	const auto data = QJsonDocument::fromJson(payload.toUtf8()).object();
	const auto id = data.value(u"id"_q).toInt();
	// -4 releases the Python builder without invoking a button listener.
	const auto dismiss = [=] {
		Call(u"alert_click"_q, QJsonObject{
			{ u"id"_q, id },
			{ u"which"_q, -4 },
		});
	};
	const auto controller = ActiveController();
	if (!controller) {
		dismiss();
		return;
	}
	const auto title = data.value(u"title"_q).toString();
	const auto message = data.value(u"message"_q).toString();
	const auto items = data.value(u"items"_q).toArray();
	const auto buttons = data.value(u"buttons"_q).toArray();
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		const auto answered = std::make_shared<bool>(false);
		const auto weak = base::make_weak(box);
		box->boxClosing() | rpl::on_next([=] {
			if (!std::exchange(*answered, true)) {
				dismiss();
			}
		}, box->lifetime());
		const auto answer = [=](int which) {
			if (*answered) {
				return;
			}
			*answered = true;
			Call(u"alert_click"_q, QJsonObject{
				{ u"id"_q, id },
				{ u"which"_q, which },
			});
			if (weak) {
				weak->closeBox();
			}
		};
		if (!title.isEmpty()) {
			box->setTitle(rpl::single(title));
		}
		if (!message.isEmpty()) {
			box->addRow(object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(message),
				st::boxLabel))->setSelectable(true);
		}
		for (auto i = 0; i != items.size(); ++i) {
			const auto button = box->verticalLayout()->add(
				object_ptr<Ui::SettingsButton>(
					box,
					rpl::single(items[i].toString()),
					st::settingsButtonNoIcon));
			button->setClickedCallback([=] {
				answer(i);
			});
		}
		for (const auto &value : buttons) {
			const auto entry = value.toObject();
			const auto which = entry.value(u"which"_q).toInt();
			box->addButton(
				rpl::single(entry.value(u"text"_q).toString()),
				[=] {
					answer(which);
				});
		}
		if (buttons.isEmpty()) {
			box->addButton(tr::lng_close(), [=] { box->closeBox(); });
		}
	}));
}

// Native

PyObject *NativeSetHookMask(PyObject *self, PyObject *args) {
	int mask = 0;
	if (!PyArg_ParseTuple(args, "i", &mask)) {
		return nullptr;
	}
	SetSubscriptions(uint64(mask));
	return Py_BuildValue("");
}

[[nodiscard]] bool RequestPending(const QString &token) {
	return Instance().started
		&& !Extera::Bool(u"plugins_safe_mode"_q)
		&& Call(u"request_pending"_q, { { u"token"_q, token } }).toBool();
}

void FinishRead(
		const QString &token,
		Main::Session *session,
		QJsonObject result) {
	if (!Instance().started || Extera::Bool(u"plugins_safe_mode"_q)) {
		return;
	}
	const auto controller = ActiveController();
	if (!session || !controller || &controller->session() != session) {
		result = QJsonObject{ { u"error"_q, u"DESKTOP_ACCOUNT_UNAVAILABLE"_q } };
	} else {
		result.insert(u"account"_q, AccountIndex(session));
	}
	result.insert(u"token"_q, token);
	Call(u"request_callback"_q, result);
}

void ExportAvatar(
		const QString &token,
		not_null<PeerData*> peer,
		const std::shared_ptr<Ui::PeerUserpicView> &view,
		int attempts) {
	if (!RequestPending(token)) {
		return;
	}
	const auto session = &peer->session();
	const auto controller = ActiveController();
	if (!controller || &controller->session() != session) {
		FinishRead(token, nullptr, {});
		return;
	}
	if (attempts > 0 && peer->hasUserpic() && peer->useEmptyUserpic(*view)) {
		base::call_delayed(150, session, [=] {
			ExportAvatar(token, peer, view, attempts - 1);
		});
		return;
	}
	const auto &directory = UploadDirectory();
	const auto path = directory.filePath(u"avatar_%1_%2.png"_q
		.arg(AccountIndex(session)).arg(peer->id.value));
	const auto image = PeerData::GenerateUserpicImage(peer, *view, 320, 0);
	auto file = QSaveFile(path);
	if (directory.isValid() && file.open(QIODevice::WriteOnly)
		&& image.save(&file, "PNG") && file.commit()) {
		FinishRead(token, session, { { u"path"_q, path } });
	} else {
		FinishRead(token, session, { { u"error"_q, u"DESKTOP_AVATAR_UNAVAILABLE"_q } });
	}
}

void SendReadRequest(const QJsonObject &request) {
	const auto token = request.value(u"token"_q).toString();
	if (token.isEmpty() || !RequestPending(token)) {
		return;
	}
	const auto session = SendSession(request.value(u"account"_q).toInt(-1));
	if (!session) {
		FinishRead(token, nullptr, {});
		return;
	}
	const auto fail = [=](const MTP::Error &error) {
		FinishRead(token, session, {
			{ u"code"_q, error.code() },
			{ u"error"_q, error.type() },
		});
	};
	const auto name = request.value(u"name"_q).toString();
	if (name == u"desktop_avatar"_q) {
		const auto id = request.value(u"peer"_q).toInteger();
		if (id && id != (std::numeric_limits<qint64>::min)()) {
			if (const auto peer = ResolveDialog(session, id)) {
				ExportAvatar(token, peer, std::make_shared<Ui::PeerUserpicView>(
					peer->createUserpicView()), 40);
				return;
			}
		}
	} else if (name == u"TL_contacts_resolveUsername"_q) {
		const auto username = request.value(u"username"_q).toString();
		static const auto pattern = QRegularExpression(u"^[a-zA-Z0-9_]{1,32}$"_q);
		if (pattern.match(username).hasMatch()) {
			session->api().request(MTPcontacts_ResolveUsername(
				MTP_flags(0),
				MTP_string(username),
				MTP_string()
			)).done([=](const MTPcontacts_ResolvedPeer &result) {
				if (!RequestPending(token)) {
					return;
				}
				const auto &data = result.c_contacts_resolvedPeer();
				session->data().processUsers(data.vusers());
				session->data().processChats(data.vchats());
				const auto peer = session->data().peerLoaded(peerFromMTP(data.vpeer()));
				if (peer) {
					FinishRead(token, session, ChatMenuContext(peer));
				} else {
					FinishRead(token, session, { { u"error"_q, u"PEER_ID_INVALID"_q } });
				}
			}).fail(fail).send();
			return;
		}
	} else if (name == u"TL_messages_getStickerSet"_q) {
		const auto id = request.value(u"set_id"_q).toString().toULongLong();
		const auto hash = request.value(u"access_hash"_q).toString();
		const auto shortName = request.value(u"short_name"_q).toString();
		static const auto pattern = QRegularExpression(u"^[a-zA-Z0-9_]{1,64}$"_q);
		if (id || pattern.match(shortName).hasMatch()) {
			const auto input = id
				? MTP_inputStickerSetID(MTP_long(id), MTP_long(hash.startsWith(u'-')
					? uint64(hash.toLongLong()) : hash.toULongLong()))
				: MTP_inputStickerSetShortName(MTP_string(shortName));
			session->api().request(MTPmessages_GetStickerSet(
				input,
				MTP_int(0)
			)).done([=](const MTPmessages_StickerSet &result) {
				if (!RequestPending(token)) {
					return;
				}
				if (result.type() != mtpc_messages_stickerSet) {
					FinishRead(token, session, { { u"error"_q, u"STICKERSET_INVALID"_q } });
					return;
				}
				const auto &data = result.c_messages_stickerSet();
				const auto &set = data.vset().c_stickerSet();
				auto documents = QJsonArray();
				for (const auto &doc : data.vdocuments().v) {
					if (doc.type() == mtpc_document) {
						documents.append(QString::number(doc.c_document().vid().v));
					}
				}
				FinishRead(token, session, {
					{ u"set_id"_q, QString::number(set.vid().v) },
					{ u"access_hash"_q, QString::number(set.vaccess_hash().v) },
					{ u"title"_q, qs(set.vtitle()) },
					{ u"short_name"_q, qs(set.vshort_name()) },
					{ u"count"_q, set.vcount().v },
					{ u"documents"_q, documents },
				});
			}).fail(fail).send();
			return;
		}
	}
	FinishRead(token, session, { { u"error"_q, u"DESKTOP_REQUEST_INVALID"_q } });
}

PyObject *NativeSendRequest(PyObject *self, PyObject *args) {
	const char *payload = nullptr;
	if (!PyArg_ParseTuple(args, "s", &payload)) {
		return nullptr;
	}
	const auto request = QJsonDocument::fromJson(QByteArray(payload)).object();
	crl::on_main([=] { SendReadRequest(request); });
	return Py_BuildValue("");
}


PyObject *NativeLog(PyObject *self, PyObject *args) {
	const char *text = nullptr;
	if (!PyArg_ParseTuple(args, "s", &text)) {
		return nullptr;
	}
	LOG(("Plugins: %1").arg(QString::fromUtf8(text)));
	return Py_BuildValue("");
}

PyObject *NativeToast(PyObject *self, PyObject *args) {
	const char *text = nullptr;
	if (!PyArg_ParseTuple(args, "s", &text)) {
		return nullptr;
	}
	const auto value = QString::fromUtf8(text);
	crl::on_main([=] { ShowToast(value); });
	return Py_BuildValue("");
}

PyObject *NativeOpenUrl(PyObject *self, PyObject *args) {
	const char *text = nullptr;
	if (!PyArg_ParseTuple(args, "s", &text)) {
		return nullptr;
	}
	const auto value = QString::fromUtf8(text);
	crl::on_main([=] { UrlClickHandler::Open(value); });
	return Py_BuildValue("");
}

PyObject *NativeCopy(PyObject *self, PyObject *args) {
	const char *text = nullptr;
	if (!PyArg_ParseTuple(args, "s", &text)) {
		return nullptr;
	}
	const auto value = QString::fromUtf8(text);
	crl::on_main([=] { QGuiApplication::clipboard()->setText(value); });
	return Py_BuildValue("");
}

PyObject *NativeSendMessage(PyObject *self, PyObject *args) {
	long long dialog = 0;
	const char *text = nullptr;
	const char *entities = nullptr;
	long long reply = 0;
	int account = -1;
	long long topic = 0;
	int silent = 0;
	int noWebpage = 0;
	int scheduled = 0;
	if (!PyArg_ParseTuple(args, "LssL|iLppi", &dialog, &text, &entities, &reply,
			&account, &topic, &silent, &noWebpage, &scheduled)) {
		return nullptr;
	}
	const auto textValue = QString::fromUtf8(text);
	const auto entitiesValue = QString::fromUtf8(entities);
	crl::on_main([=] {
		SendFromPlugin(dialog, textValue, entitiesValue, reply, account, topic,
			silent != 0, noWebpage != 0, scheduled);
	});
	return Py_BuildValue("");
}

PyObject *NativeSendFile(PyObject *self, PyObject *args) {
	long long dialog = 0;
	const char *path = nullptr;
	long long reply = 0;
	int asDocument = 0;
	const char *caption = "";
	const char *entities = "[]";
	int account = -1;
	long long topic = 0;
	int silent = 0;
	int spoiler = 0;
	int scheduled = 0;
	if (!PyArg_ParseTuple(args, "Ls|LpssiLppi", &dialog, &path, &reply,
			&asDocument, &caption, &entities, &account, &topic,
			&silent, &spoiler, &scheduled)) {
		return nullptr;
	}
	const auto value = QString::fromUtf8(path);
	const auto text = QString::fromUtf8(caption);
	const auto tags = QString::fromUtf8(entities);
	crl::on_main([=] {
		SendFileFromPlugin(dialog, value, reply, asDocument != 0, text, tags, account, topic,
			silent != 0, spoiler != 0, scheduled);
	});
	return Py_BuildValue("");
}

void LogPythonFailure() {
	// PyErr_Print would exit the client on SystemExit. Use only functions
	// from python311.dll: data imports break MSVC delay loading.
	auto type = static_cast<PyObject*>(nullptr);
	auto value = static_cast<PyObject*>(nullptr);
	auto traceback = static_cast<PyObject*>(nullptr);
	PyErr_Fetch(&type, &value, &traceback);
	const auto name = type ? PyObject_GetAttrString(type, "__name__") : nullptr;
	LOG(("Plugins Error: uncaught exception %1").arg(FromPy(name)));
	Py_XDECREF(name);
	Py_XDECREF(traceback);
	Py_XDECREF(value);
	Py_XDECREF(type);
	PyErr_Clear();
}

PyObject *NativeRunOnMain(PyObject *self, PyObject *args) {
	PyObject *callable = nullptr;
	int delay = 0;
	if (!PyArg_ParseTuple(args, "O|i", &callable, &delay)) {
		return nullptr;
	}
	if (!PyCallable_Check(callable)) {
		return Py_BuildValue("");
	}
	Py_INCREF(callable);
	const auto run = [=] {
		auto gil = Gil();
		if (!Instance().started || Extera::Bool(u"plugins_safe_mode"_q)) {
			Py_DECREF(callable);
			return;
		}
		const auto result = PyObject_CallNoArgs(callable);
		if (!result) {
			LogPythonFailure();
		}
		Py_XDECREF(result);
		Py_DECREF(callable);
	};
	if (delay > 0) {
		crl::on_main([=] { base::call_delayed(delay, run); });
	} else {
		crl::on_main(run);
	}
	return Py_BuildValue("");
}

PyObject *NativeShowAlert(PyObject *self, PyObject *args) {
	const char *payload = nullptr;
	if (!PyArg_ParseTuple(args, "s", &payload)) {
		return nullptr;
	}
	const auto value = QString::fromUtf8(payload);
	crl::on_main([=] { ShowAlert(value); });
	return Py_BuildValue("");
}

PyObject *NativeSettingsChanged(PyObject *self, PyObject *args) {
	const char *id = nullptr;
	if (!PyArg_ParseTuple(args, "s", &id)) {
		return nullptr;
	}
	const auto value = QString::fromUtf8(id);
	crl::on_main([=] { Instance().settingsChanges.fire_copy(value); });
	return Py_BuildValue("");
}

PyObject *NativeCurrentPeer(PyObject *self, PyObject *args) {
	return PyLong_FromLongLong(CurrentDialog.load());
}

PyMethodDef NativeMethods[] = {
	{ "set_hook_mask", NativeSetHookMask, METH_VARARGS, nullptr },
	{ "send_request", NativeSendRequest, METH_VARARGS, nullptr },
	{ "log", NativeLog, METH_VARARGS, nullptr },
	{ "toast", NativeToast, METH_VARARGS, nullptr },
	{ "open_url", NativeOpenUrl, METH_VARARGS, nullptr },
	{ "copy", NativeCopy, METH_VARARGS, nullptr },
	{ "send_message", NativeSendMessage, METH_VARARGS, nullptr },
	{ "send_file", NativeSendFile, METH_VARARGS, nullptr },
	{ "run_on_main", NativeRunOnMain, METH_VARARGS, nullptr },
	{ "show_alert", NativeShowAlert, METH_VARARGS, nullptr },
	{ "settings_changed", NativeSettingsChanged, METH_VARARGS, nullptr },
	{ "current_peer", NativeCurrentPeer, METH_VARARGS, nullptr },
	{ nullptr, nullptr, 0, nullptr },
};

PyModuleDef NativeModule = {
	PyModuleDef_HEAD_INIT,
	"_extera",
	nullptr,
	-1,
	NativeMethods,
};

PyObject *InitNativeModule() {
	const auto module = PyModule_Create(&NativeModule);
	if (module && PyModule_AddStringConstant(
			module,
			"upload_dir",
			UploadDirectory().path().toUtf8().constData()) < 0) {
		Py_DECREF(module);
		return nullptr;
	}
	return module;
}

[[nodiscard]] bool InitInterpreter(const QString &runtime) {
	auto config = PyConfig();
	PyConfig_InitIsolatedConfig(&config);
	const auto finish = [&](PyStatus status) {
		if (PyStatus_Exception(status)) {
			Instance().error = QString::fromUtf8(status.err_msg
				? status.err_msg
				: "Python init failed");
			PyConfig_Clear(&config);
			return false;
		}
		return true;
	};
	const auto home = QDir::toNativeSeparators(runtime).toStdWString();
	if (!finish(PyConfig_SetString(&config, &config.home, home.c_str()))) {
		return false;
	}
	config.module_search_paths_set = 1;
	const auto paths = QStringList{
		runtime + u"python311.zip"_q,
		runtime,
		runtime + u"Lib/site-packages"_q,
		runtime + u"extera"_q,
	};
	for (const auto &path : paths) {
		const auto value = QDir::toNativeSeparators(path).toStdWString();
		if (!finish(PyWideStringList_Append(
				&config.module_search_paths,
				value.c_str()))) {
			return false;
		}
	}
	config.write_bytecode = 0;
	config.install_signal_handlers = 0;
	if (!finish(Py_InitializeFromConfig(&config))) {
		return false;
	}
	PyConfig_Clear(&config);
	return true;
}

} // namespace

bool Available() {
	return QFile::exists(RuntimePath() + u"python311.dll"_q)
		&& QFile::exists(RuntimePath() + u"python311.zip"_q)
		&& QFile::exists(RuntimePath() + u"extera/extera_host.py"_q);
}

bool Started() {
	return Instance().started;
}

QString RuntimeError() {
	return Instance().error;
}

void Start() {
	auto &state = Instance();
	if (state.started || !Extera::Bool(u"plugins_enabled"_q)) {
		return;
	}
	if (!Extera::Runtime::Ensure()) {
		state.error = u"Could not unpack the bundled Python runtime"_q;
		return;
	}
	if (!Available()) {
		state.error = u"Python runtime not found"_q;
		return;
	}
	const auto dll = QDir::toNativeSeparators(
		RuntimePath() + u"python311.dll"_q).toStdWString();
	if (!LoadLibraryW(dll.c_str())) {
		state.error = u"python311.dll could not be loaded"_q;
		return;
	}
	if (PyImport_AppendInittab("_extera", InitNativeModule) == -1) {
		state.error = u"Native module registration failed"_q;
		return;
	}
	if (!InitInterpreter(RuntimePath())) {
		LOG(("Plugins Error: %1").arg(state.error));
		return;
	}
	const auto module = PyImport_ImportModule("extera_host");
	if (!module) {
		LogPythonFailure();
		state.error = u"extera_host import failed"_q;
		state.mainThread = PyEval_SaveThread();
		return;
	}
	state.dispatch = PyObject_GetAttrString(module, "dispatch");
	Py_DECREF(module);
	state.mainThread = PyEval_SaveThread();
	state.started = (state.dispatch != nullptr);
	if (!state.started) {
		return;
	}
	QDir().mkpath(DataPath() + u"plugins"_q);
	if (QFile::exists(StartMarkerPath())
		&& !Extera::Bool(u"plugins_safe_mode"_q)) {
		Extera::Config::Instance().setBool(u"plugins_safe_mode"_q, true);
		Extera::Config::Instance().saveNow();
		ShowAutoSafeModeBox();
	}
	WatchPluginStartup(Extera::Bool(u"plugins_safe_mode"_q));
	// Seed UserConfig before on_plugin_load. Python callbacks may run off
	// the UI thread, so they only read this snapshot of the selected account.
	Core::App().domain().activeSessionValue()
	| rpl::on_next([](Main::Session *session) {
		CurrentDialog = 0;
		auto data = QJsonObject();
		if (session) {
			const auto user = session->user();
			data.insert(u"account"_q, AccountIndex(session));
			data.insert(u"self_id"_q, double(DialogId(user)));
			data.insert(u"self_name"_q, user->name());
			data.insert(u"self_username"_q, user->username());
		}
		Call(u"active_account"_q, data);
	}, state.lifetime);
	Call(u"init"_q, QJsonObject{
		{ u"plugins"_q, DataPath() + u"plugins"_q },
		{ u"settings"_q, DataPath() + u"settings"_q },
		{ u"safe_mode"_q, Extera::Bool(u"plugins_safe_mode"_q) },
	});
	Extera::Config::Instance().boolChanges(u"plugins_safe_mode"_q)
	| rpl::skip(1) | rpl::on_next([](bool enabled) {
		WatchPluginStartup(enabled);
		Call(u"set_safe_mode"_q, QJsonObject{ { u"enabled"_q, enabled } });
		notifyListChanged();
	}, state.lifetime);
	const auto connection = QObject::connect(
		qGuiApp,
		&QGuiApplication::applicationStateChanged,
		[active = (QGuiApplication::applicationState() == Qt::ApplicationActive)](
				Qt::ApplicationState state) mutable {
			const auto now = (state == Qt::ApplicationActive);
			if (active != now) {
				active = now;
				if (Subscription(Event::App)) {
					Call(u"app_event"_q, { { u"event"_q, now ? u"RESUME"_q : u"PAUSE"_q } });
				}
			}
		});
	state.lifetime.add([=] { QObject::disconnect(connection); });
	Extera::Config::Instance().boolChanges(u"plugins_message_events"_q)
	| rpl::skip(1) | rpl::on_next([](bool enabled) {
		if (!enabled) {
			Call(u"drop_updates"_q);
		}
	}, state.lifetime);
	state.listChanges.fire({});
}

void Shutdown() {
	auto &state = Instance();
	if (!state.started) {
		return;
	}
	state.lifetime.destroy();
	Call(u"shutdown"_q);
	SetSubscriptions(0);
	state.started = false;
	QFile::remove(StartMarkerPath());
}

QJsonValue Call(const QString &method, const QJsonObject &args) {
	auto &state = Instance();
	if (!state.started) {
		return QJsonValue();
	}
	const auto payload = QJsonDocument(args).toJson(QJsonDocument::Compact);
	auto response = QString();
	{
		auto gil = Gil();
		const auto result = PyObject_CallFunction(
			state.dispatch,
			"ss",
			method.toUtf8().constData(),
			payload.constData());
		if (!result) {
			LogPythonFailure();
			return QJsonValue();
		}
		response = FromPy(result);
		Py_DECREF(result);
	}
	const auto object = QJsonDocument::fromJson(response.toUtf8()).object();
	if (!object.value(u"ok"_q).toBool()) {
		LOG(("Plugins Error: %1 failed: %2"
			).arg(method
			).arg(object.value(u"error"_q).toString()));
		return QJsonValue();
	}
	return object.value(u"result"_q);
}

bool Bypassing() {
	return BypassFlag;
}

int64 DialogId(not_null<PeerData*> peer) {
	if (const auto user = peer->asUser()) {
		return int64(peerToUser(user->id).bare);
	} else if (const auto chat = peer->asChat()) {
		return -int64(peerToChat(chat->id).bare);
	} else if (const auto channel = peer->asChannel()) {
		return -int64(peerToChannel(channel->id).bare);
	}
	return 0;
}

bool SentByPlugin(const QString &filename) {
	const auto base = QFileInfo(filename).completeBaseName().toLower();
	return !base.isEmpty() && PluginSentNames().contains(base);
}

bool IsTrustedSource(not_null<PeerData*> peer) {
	if (ProjectBadges::IsTrustedPluginSource(peer)) {
		return true;
	}
	const auto channel = peer->asChannel();
	if (!channel) {
		return false;
	}
	const auto bare = uint64(peerToChannel(channel->id).bare);
	static const auto trusted = std::array<uint64, 4>{
		2562664432ULL,
		2661845134ULL,
		4433892778ULL,
		4478798161ULL,
	};
	return ranges::contains(trusted, bare);
}

uint64 Subscription(Event event) {
	const auto token = Subscriptions.load();
	return (token & uint64(event)) ? token : 0;
}

QJsonObject ChatMenuContext(not_null<PeerData*> peer) {
	return QJsonObject{
		{ u"peer"_q, double(DialogId(peer)) },
		{ u"account"_q, AccountIndex(&peer->session()) },
		{ u"self_id"_q, double(DialogId(peer->session().user())) },
		{ u"peer_name"_q, peer->name() },
		{ u"peer_username"_q, peer->username() },
		{ u"can_send"_q, Data::CanSendTexts(peer, false) },
		{ u"forum"_q, peer->isForum() },
		{ u"emoji_status"_q, QString::number(peer->emojiStatusId().documentId) },
		{ u"peer_kind"_q, peer->isUser() ? u"user"_q
			: peer->isChat() ? u"chat"_q : u"channel"_q },
		{ u"bot"_q, peer->isBot() },
		{ u"megagroup"_q, peer->isMegagroup() },
		{ u"broadcast"_q, peer->isBroadcast() },
	};
}

QJsonObject MenuContext(not_null<HistoryItem*> item, bool exportFile) {
	const auto history = item->history();
	auto result = ChatMenuContext(history->peer);
	const auto &original = item->originalText();
	result.insert(u"message_id"_q, double(item->id.bare));
	result.insert(u"message_text"_q, original.text);
	result.insert(u"entities"_q, EntitiesForPlugin(original.entities));
	result.insert(u"reply_to"_q, double(item->replyToId().bare));
	result.insert(u"out"_q, item->out());
	result.insert(u"date"_q, double(item->date()));
	result.insert(u"post"_q, item->isPost());
	result.insert(u"silent"_q, item->isSilent());
	result.insert(u"pinned"_q, item->isPinned());
	result.insert(u"mentioned"_q, item->mentionsMe());
	if (const auto bot = item->viaBot()) {
		result.insert(u"via_bot_id"_q, double(DialogId(bot)));
	}
	if (const auto edit = item->Get<HistoryMessageEdited>()) {
		result.insert(u"edit_date"_q, double(edit->date));
	}
	if (const auto forward = item->Get<HistoryMessageForwarded>()) {
		auto header = QJsonObject{ { u"date"_q, double(forward->originalDate) } };
		if (forward->originalSender && !forward->originalHiddenSenderInfo) {
			header.insert(u"peer"_q, double(DialogId(forward->originalSender)));
		}
		result.insert(u"forward"_q, header);
	}
	if (history->isForum()) {
		result.insert(u"topic"_q, double(item->topicRootId().bare));
	}
	if (const auto from = item->from()) {
		result.insert(u"sender_id"_q, double(DialogId(from)));
		result.insert(u"sender_name"_q, from->name());
		result.insert(u"sender_username"_q, from->username());
		result.insert(u"sender_emoji_status"_q, QString::number(from->emojiStatusId().documentId));
	}
	if (exportFile) {
		// Metadata for animated emoji already displayed in the message.
		// Never start document downloads while opening a context menu.
		auto documents = QJsonArray();
		auto seen = base::flat_set<DocumentId>();
		for (const auto &entity : original.entities) {
			if (entity.type() != EntityType::CustomEmoji) {
				continue;
			}
			const auto id = Data::ParseCustomEmojiData(entity.data());
			if (!id || seen.contains(id)) {
				continue;
			}
			seen.insert(id);
			const auto sticker = history->owner().document(id)->sticker();
			if (sticker && sticker->set.id) {
				documents.append(QJsonObject{
					{ u"id"_q, QString::number(id) },
					{ u"alt"_q, sticker->alt },
					{ u"set_id"_q, QString::number(sticker->set.id) },
					{ u"set_hash"_q, QString::number(sticker->set.accessHash) },
				});
			}
		}
		if (!documents.isEmpty()) {
			result.insert(u"emoji_documents"_q, documents);
		}
	}
	if (item->media()) {
		result.insert(u"reply_media"_q, ExportReplyMedia(history, item->id, exportFile));
	}
	return result;
}

bool OnSendMessage(Api::MessageToSend &message) {
	if (!Subscription(Event::Send) || BypassFlag || message.textWithTags.text.isEmpty()) {
		return false;
	}
	const auto history = message.action.history;
	const auto &reply = message.action.replyTo;
	const auto replyTo = (reply.messageId.peer == history->peer->id)
		? reply.messageId.msg
		: MsgId();
	const auto &text = message.textWithTags.text;
	CurrentDialog = DialogId(history->peer);
	auto args = ChatMenuContext(history->peer);
	args.insert(u"text"_q, text);
	args.insert(u"reply_to"_q, double(replyTo.bare));
	args.insert(u"topic"_q, double(reply.topicRootId.bare));
	args.insert(u"silent"_q, ShouldSendSilent(history->peer, message.action.options));
	args.insert(u"no_webpage"_q, message.webPage.removed);
	args.insert(u"schedule_date"_q, double(message.action.options.scheduled));
	if (!message.textWithTags.tags.empty()) {
		args.insert(u"entities"_q, EntitiesForPlugin(
			TextUtilities::ConvertTextTagsToEntities(message.textWithTags.tags)));
	}
	if (replyTo) {
		if (const auto item = history->owner().message(reply.messageId)
			; item && !item->isEphemeral() && !item->ttlDestroyAt() && item->allowsForward()) {
			const auto trimmed = QStringView(text).trimmed();
			const auto command = trimmed.startsWith(u'.')
				|| trimmed.startsWith(u'/') || trimmed.startsWith(u'!');
			args.insert(u"reply_context"_q, MenuContext(item, command));
		}
	}
	const auto result = Call(u"send_hook"_q, args).toObject();
	const auto strategy = result.value(u"strategy"_q).toString();
	if (strategy != u"modify"_q) {
		return strategy == u"cancel"_q;
	}
	const auto updated = result.value(u"text"_q);
	if (updated.isString()) {
		auto next = updated.toString();
		auto tags = TextUtilities::ConvertEntitiesToTextTags(
			ParseEntities(result.value(u"entities"_q).toArray(), next));
		message.textWithTags = TextWithTags{ std::move(next), std::move(tags) };
	}
	if (const auto silent = result.value(u"silent"_q); silent.isBool()) {
		message.action.options.silent = (silent.toBool()
			!= AyuSettings::ghost(&history->session()).shouldSendWithoutSound());
	}
	if (const auto hide = result.value(u"no_webpage"_q); hide.isBool()) {
		message.webPage.removed = hide.toBool();
	}
	return false;
}

bool CancelTyping(not_null<PeerData*> peer, int64 topic) {
	auto args = ChatMenuContext(peer);
	args.insert(u"topic"_q, double(topic));
	return Call(u"typing_hook"_q, args).toBool();
}

void RequestFinished(
		uint64 subscription,
		not_null<PeerData*> peer,
		bool typing,
		const QString &error,
		int code,
		const QString &response,
		int messageId,
		int date) {
	if (!subscription || subscription != Subscriptions.load()) {
		return;
	}
	auto data = ChatMenuContext(peer);
	data.insert(u"name"_q, typing ? u"TL_messages_setTyping"_q : u"TL_messages_sendMessage"_q);
	data.insert(u"error"_q, error);
	data.insert(u"code"_q, code);
	data.insert(u"response"_q, response);
	data.insert(u"message_id"_q, messageId);
	data.insert(u"date"_q, date);
	crl::on_main(&peer->session(), [=] {
		if (subscription == Subscriptions.load()) {
			Call(u"request_post"_q, data);
		}
	});
}

namespace {

[[nodiscard]] bool WantsUpdates(not_null<Main::Session*> session) {
	if (!Subscription(Event::Incoming) || !Extera::Bool(u"plugins_message_events"_q)) {
		return false;
	}
	const auto controller = ActiveController();
	return controller && &controller->session() == session.get();
}

void QueueUpdate(not_null<Main::Session*> session, QJsonObject data) {
	const auto token = Subscriptions.load();
	crl::on_main(session, [=] {
		if (token == Subscriptions.load() && WantsUpdates(session)) {
			Call(u"queue_update"_q, data);
		}
	});
}

} // namespace

void NotifyMessage(not_null<HistoryItem*> item, bool edited) {
	if (!Subscription(Event::Incoming)) {
		return;
	}
	const auto history = item->history();
	const auto peer = history->peer;
	if (!WantsUpdates(&history->session()) || !item->isRegular() || item->out()
		|| item->isService() || item->isEphemeral() || item->ttlDestroyAt() || !item->allowsForward()
		|| peer->isNotificationsUser() || peer->isServiceUser()) {
		return;
	}
	auto data = MenuContext(item, false);
	data.insert(u"name"_q, peer->isChannel()
		? (edited ? u"TL_updateEditChannelMessage"_q : u"TL_updateNewChannelMessage"_q)
		: (edited ? u"TL_updateEditMessage"_q : u"TL_updateNewMessage"_q));
	QueueUpdate(&history->session(), std::move(data));
}

void NotifyDeleted(not_null<Main::Session*> session, PeerData *channel, QJsonArray ids) {
	if (ids.isEmpty() || !WantsUpdates(session)) {
		return;
	}
	auto data = channel ? ChatMenuContext(channel) : QJsonObject();
	data.insert(u"account"_q, AccountIndex(session));
	data.insert(u"name"_q, channel
		? u"TL_updateDeleteChannelMessages"_q : u"TL_updateDeleteMessages"_q);
	data.insert(u"ids"_q, std::move(ids));
	QueueUpdate(session, std::move(data));
}

void NotifyScreen(not_null<PeerData*> peer, bool profile, bool opening) {
	const auto token = Subscription(Event::Screens);
	if (!token) {
		return;
	}
	auto data = ChatMenuContext(peer);
	data.insert(u"screen"_q, profile ? u"ProfileActivity"_q : u"ChatActivity"_q);
	data.insert(u"event"_q, opening ? u"onFragmentCreate"_q : u"onFragmentDestroy"_q);
	crl::on_main(&peer->session(), [=] {
		if (token == Subscriptions.load()) {
			Call(u"screen_event"_q, data);
			if (opening && !profile && token == Subscriptions.load()) {
				auto resume = data;
				resume.insert(u"event"_q, u"onResume"_q);
				Call(u"screen_event"_q, resume);
			}
		}
	});
}

std::vector<MenuItem> MenuItems(const QString &type, const QJsonObject &context) {
	auto result = std::vector<MenuItem>();
	if (!Subscription(Event::Menus)) {
		return result;
	}
	const auto list = Call(u"menu_list"_q, QJsonObject{
		{ u"type"_q, type },
		{ u"context"_q, context },
	}).toArray();
	for (const auto &value : list) {
		const auto entry = value.toObject();
		result.push_back({
			entry.value(u"id"_q).toString(),
			entry.value(u"token"_q).toString(),
			entry.value(u"text"_q).toString(),
		});
	}
	return result;
}

void ClickMenuItem(const MenuItem &item, QJsonObject context) {
	if (context.contains(u"peer"_q)) {
		CurrentDialog = int64(context.value(u"peer"_q).toDouble());
	}
	Call(u"menu_click"_q, QJsonObject{
		{ u"id"_q, item.id },
		{ u"token"_q, item.token },
		{ u"context"_q, context },
	});
}


rpl::producer<> listChanges() {
	return Instance().listChanges.events();
}

rpl::producer<QString> settingsChanges() {
	return Instance().settingsChanges.events();
}

void notifyListChanged() {
	Instance().listChanges.fire({});
}

} // namespace Extera::Plugins
