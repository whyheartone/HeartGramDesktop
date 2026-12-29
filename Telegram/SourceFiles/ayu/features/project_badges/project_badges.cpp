#include "ayu/features/project_badges/project_badges.h"

#if __has_include("ayu/features/project_badges/badge_secrets.h")
#include "ayu/features/project_badges/badge_secrets.h"
#else
#include "ayu/features/project_badges/badge_secrets.example.h"
#endif
#include "ayu/ui/boxes/donate_info_box.h"
#include "ayu/ui/toasts.h"
#include "ui/painter.h"
#include "ui/text/text_custom_emoji.h"
#include "styles/style_premium.h"
#include <QtGui/QTextCursor>
#include <QtGui/QPainterPath>
#include "ayu/features/project_badges/badge_content.h"
#include "boxes/sticker_pack_picker.h"
#include "data/stickers/data_custom_emoji.h"
#include "ui/text/text_utilities.h"
#include "ui/widgets/fields/input_field.h"
#include "styles/style_widgets.h"
#include <QtCore/QPointer>
#include "ui/toast/toast.h"
#include "styles/style_ayu_styles.h"
#include "styles/style_chat.h"

#include "apiwrap.h"
#include "base/flat_map.h"
#include "base/timer.h"
#include "core/application.h"
#include "core/ui_integration.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_document.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "data/stickers/data_stickers.h"
#include "data/stickers/data_stickers_set.h"
#include "extera/extera_config.h"
#include "extera/extera_text.h"
#include "lang/lang_keys.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "settings.h"
#include "settings/settings_common.h"
#include "ui/basic_click_handlers.h"
#include "ui/layers/generic_box.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/wrap/padding_wrap.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTimer>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <openssl/evp.h>

#include <map>

object_ptr<Ui::RpWidget> HeartGramBadgeToastIcon(
	not_null<PeerData*> peer,
	Info::Profile::Badge::Content content);

namespace ProjectBadges {
namespace {

// The heart used when a level has no emoji of its own.
constexpr auto kHeartEmoji = DocumentId(5278611606756942667ULL);
constexpr auto kRefreshInterval = 5 * 60 * 1000;

struct Entry {
	Kind kind = Kind::Client;
	bool owner = false;
};

struct BadgeData {
	base::flat_map<qint64, Entry> entries;
	base::flat_map<qint64, QString> customText;
	base::flat_map<qint64, QString> customEmoji;
	std::map<QString, QString> texts;
	std::map<QString, QString> projects;
	std::map<QString, QString> emoji;
	std::map<QString, Content::Button> buttons;
	base::flat_set<qint64> hideDefaultButton;
	QJsonObject numbers;
	QString project = u"whyheartone"_q;
	QString bot;
	SupportBlock support;
	std::vector<QString> supportEmoji;
	base::flat_map<qint64, QString> extraProject;
	base::flat_map<qint64, std::vector<Content::Button>> extraButtons;
	base::flat_set<qint64> trustedSources;
	base::flat_set<QString> verifiedPlugins;
};

struct State {
	BadgeData data;
	QByteArray etag;
	QNetworkAccessManager *manager = nullptr;
	QTimer *timer = nullptr;
	base::flat_map<QString, DocumentId> resolved;
	base::flat_set<QString> pending;
	Main::Session *session = nullptr;
	bool started = false;
	bool requested = false;
	bool refreshPending = false;
};

State &Instance() {
	static auto result = State();
	return result;
}

rpl::lifetime &Lifetime() {
	static auto result = rpl::lifetime();
	return result;
}

rpl::event_stream<> &UpdatesStream() {
	static auto result = rpl::event_stream<>();
	return result;
}

[[nodiscard]] QString CachePath() {
	return cWorkingDir() + u"tdata/project_badges.json"_q;
}

[[nodiscard]] QString EtagPath() {
	return cWorkingDir() + u"tdata/project_badges.etag"_q;
}

[[nodiscard]] QString LevelName(Kind kind, bool owner) {
	if (owner) {
		return u"owner"_q;
	}
	switch (kind) {
	case Kind::Developer: return u"developer"_q;
	case Kind::Official: return u"official"_q;
	case Kind::Supporter: return u"supporter"_q;
	case Kind::Client: break;
	}
	return u"client"_q;
}

[[nodiscard]] QString DefaultProject(const QString &level) {
	if (level == u"developer"_q || level == u"supporter"_q) {
		return u"HeartGram"_q;
	} else if (level == u"client"_q) {
		return u"whyheartone VPN"_q;
	}
	return QString();
}

[[nodiscard]] QString DefaultText(const QString &level) {
	if (level == u"owner"_q) {
		return u"{name} является создателем проектов whyheartone."_q;
	} else if (level == u"developer"_q) {
		return u"{name} является членом команды разработчиков {project}."_q;
	} else if (level == u"official"_q) {
		return u"{name} является официальным ресурсом {project}."_q;
	} else if (level == u"supporter"_q) {
		return u"{name} поддержал(а) разработку {project} и получил(а) уникальный значок."_q;
	}
	return u"{name} пользуется {project}."_q;
}

[[nodiscard]] qint64 KeyFor(not_null<PeerData*> peer) {
	if (const auto user = peer->asUser()) {
		return qint64(peerToUser(user->id).bare);
	} else if (const auto channel = peer->asChannel()) {
		return -qint64(peerToChannel(channel->id).bare);
	} else if (const auto chat = peer->asChat()) {
		return -qint64(peerToChat(chat->id).bare);
	}
	return 0;
}

[[nodiscard]] qint64 IdFromJson(const QJsonValue &value) {
	return value.isString()
		? value.toString().trimmed().toLongLong()
		: qint64(value.toDouble());
}

// AES-256-GCM: iv(12) | cipher | tag(16), base64. The key is two XOR halves
// (the same ones the phone plugin keeps), assembled only for the call.
[[nodiscard]] QByteArray Unseal(const QString &sealed) {
	const auto raw = QByteArray::fromBase64(sealed.toLatin1());
	if (raw.size() < 12 + 16) {
		return {};
	}
	auto key = std::array<unsigned char, 32>();
	for (auto i = 0; i != int(key.size()); ++i) {
		key[i] = Secrets::kSealA[i] ^ Secrets::kSealB[i];
	}
	const auto cipherSize = raw.size() - 12 - 16;
	const auto data = reinterpret_cast<const unsigned char*>(raw.constData());
	auto result = QByteArray(cipherSize, Qt::Uninitialized);
	auto ok = false;
	if (const auto ctx = EVP_CIPHER_CTX_new()) {
		auto length = 0;
		ok = EVP_DecryptInit_ex(
				ctx,
				EVP_aes_256_gcm(),
				nullptr,
				nullptr,
				nullptr) == 1
			&& EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) == 1
			&& EVP_DecryptInit_ex(ctx, nullptr, nullptr, key.data(), data) == 1
			&& EVP_DecryptUpdate(
				ctx,
				reinterpret_cast<unsigned char*>(result.data()),
				&length,
				data + 12,
				cipherSize) == 1
			&& EVP_CIPHER_CTX_ctrl(
				ctx,
				EVP_CTRL_GCM_SET_TAG,
				16,
				const_cast<unsigned char*>(data + 12 + cipherSize)) == 1;
		if (ok) {
			auto tail = 0;
			ok = EVP_DecryptFinal_ex(
				ctx,
				reinterpret_cast<unsigned char*>(result.data()) + length,
				&tail) == 1;
		}
		EVP_CIPHER_CTX_free(ctx);
	}
	key.fill(0);
	return ok ? result : QByteArray();
}

[[nodiscard]] QString ListUrl() {
	auto raw = QByteArray(int(Secrets::kSrc.size()), Qt::Uninitialized);
	for (auto i = 0; i != int(Secrets::kSrc.size()); ++i) {
		raw[i] = char(
			Secrets::kSrc[i] ^ Secrets::kSrcKey[i % Secrets::kSrcKey.size()]);
	}
	return QString::fromUtf8(raw);
}

void NotifyPeers() {
	auto &state = Instance();
	if (!state.session) {
		return;
	}
	auto &owner = state.session->data();
	for (const auto &[key, entry] : state.data.entries) {
		auto peer = (PeerData*)nullptr;
		if (key > 0) {
			peer = owner.peerLoaded(peerFromUser(UserId(uint64(key))));
		} else {
			const auto bare = uint64(-key);
			peer = owner.peerLoaded(peerFromChannel(ChannelId(bare)));
			if (!peer) {
				peer = owner.peerLoaded(peerFromChat(ChatId(bare)));
			}
		}
		if (peer) {
			state.session->changes().peerUpdated(
				peer,
				Data::PeerUpdate::Flag::EmojiStatus);
		}
	}
}

void Changed() {
	UpdatesStream().fire({});
	NotifyPeers();
}

[[nodiscard]] bool IsNumber(const QString &ref) {
	if (ref.isEmpty()) {
		return false;
	}
	for (const auto ch : ref) {
		if (!ch.isDigit()) {
			return false;
		}
	}
	return true;
}

void Resolve(const QString &ref) {
	auto &state = Instance();
	if (ref.isEmpty()
		|| IsNumber(ref)
		|| state.resolved.contains(ref)
		|| state.pending.contains(ref)
		|| !state.session) {
		return;
	}
	const auto slash = ref.lastIndexOf('/');
	if (slash <= 0) {
		return;
	}
	const auto name = ref.left(slash);
	const auto index = ref.mid(slash + 1).toInt();
	const auto session = state.session;
	state.pending.emplace(ref);
	session->api().request(MTPmessages_GetStickerSet(
		MTP_inputStickerSetShortName(MTP_string(name)),
		MTP_int(0)
	)).done(crl::guard(session, [=](const MTPmessages_StickerSet &result) {
		auto &state = Instance();
		state.pending.remove(ref);
		result.match([&](const MTPDmessages_stickerSet &data) {
			const auto set = session->data().stickers().feedSetFull(data);
			if (index >= 1 && index <= int(set->stickers.size())) {
				state.resolved[ref] = set->stickers[index - 1]->id;
				Changed();
			}
		}, [](const auto &) {});
	})).fail(crl::guard(session, [=] {
		Instance().pending.remove(ref);
	})).send();
}

void ResolveAll() {
	const auto &data = Instance().data;
	for (const auto &[level, ref] : data.emoji) {
		Resolve(ref);
	}
	for (const auto &[key, ref] : data.customEmoji) {
		Resolve(ref);
	}
	for (const auto &ref : data.supportEmoji) {
		Resolve(ref);
	}
}

[[nodiscard]] DocumentId EmojiIdFor(const QString &ref) {
	if (ref.isEmpty()) {
		return kHeartEmoji;
	} else if (IsNumber(ref)) {
		return DocumentId(ref.toULongLong());
	}
	const auto &state = Instance();
	const auto i = state.resolved.find(ref);
	return (i != end(state.resolved)) ? i->second : kHeartEmoji;
}

[[nodiscard]] QString RefFor(qint64 key, const Entry &entry) {
	const auto &data = Instance().data;
	if (const auto i = data.customEmoji.find(key); i != end(data.customEmoji)) {
		return i->second;
	}
	const auto level = LevelName(entry.kind, entry.owner);
	auto find = [&](const QString &name) {
		const auto i = data.emoji.find(name);
		return (i != data.emoji.end()) ? i->second : QString();
	};
	auto result = find(level);
	if (result.isEmpty() && entry.owner) {
		result = find(u"developer"_q);
	}
	return result;
}

bool Apply(const QByteArray &body) {
	const auto document = QJsonDocument::fromJson(body);
	if (!document.isObject()) {
		return false;
	}
	const auto root = document.object();
	auto data = BadgeData();
	data.numbers = root.value(u"supporterNo"_q).toObject();
	auto secretTrust = QJsonObject();
	const auto assign = [&](const QString &name, Kind kind) {
		for (const auto &value : root.value(name).toArray()) {
			const auto id = IdFromJson(value);
			if (!id || (kind == Kind::Client && id < 0)) {
				continue;
			}
			data.entries[id] = Entry{ .kind = kind };
		}
	};
	// Lowest priority first, so the higher level wins.
	assign(u"clients"_q, Kind::Client);
	assign(u"supporters"_q, Kind::Supporter);
	assign(u"official"_q, Kind::Official);
	assign(u"developers"_q, Kind::Developer);
	for (const auto &value : root.value(u"owners"_q).toArray()) {
		const auto i = data.entries.find(IdFromJson(value));
		if (i != data.entries.end()) {
			i->second.owner = true;
		}
	}
	for (const auto name : { u"owner"_q, u"developer"_q, u"official"_q, u"supporter"_q, u"client"_q }) {
		data.texts[name] = DefaultText(name);
	}
	const auto texts = root.value(u"texts"_q).toObject();
	for (auto i = texts.begin(); i != texts.end(); ++i) {
		if (!i.value().toString().isEmpty()) {
			data.texts[i.key()] = i.value().toString();
		}
	}
	const auto emoji = root.value(u"emoji"_q).toObject();
	for (auto i = emoji.begin(); i != emoji.end(); ++i) {
		data.emoji[i.key()] = i.value().toString().trimmed();
	}
	const auto custom = root.value(u"customEmoji"_q).toObject();
	for (auto i = custom.begin(); i != custom.end(); ++i) {
		if (!i.value().toString().trimmed().isEmpty()) {
			data.customEmoji[i.key().toLongLong()] = i.value().toString().trimmed();
		}
	}
	const auto perLevel = root.value(u"projects"_q).toObject();
	for (auto i = perLevel.begin(); i != perLevel.end(); ++i) {
		if (!i.value().toString().trimmed().isEmpty()) {
			data.projects[i.key()] = i.value().toString().trimmed();
		}
	}
	if (const auto project = root.value(u"project"_q).toString().trimmed(); !project.isEmpty()) {
		data.project = project;
	}
	const auto sealed = root.value(u"sealed"_q).toString();
	if (!sealed.isEmpty()) {
		const auto plain = Unseal(sealed);
		const auto secret = QJsonDocument::fromJson(plain).object();
		secretTrust = secret.value(u"trust"_q).toObject();
		data.bot = secret.value(u"bot"_q).toString().trimmed();
		const auto texts = secret.value(u"custom"_q).toObject();
		for (auto i = texts.begin(); i != texts.end(); ++i) {
			data.customText[i.key().toLongLong()] = i.value().toString();
		}
		const auto buttons = secret.value(u"buttons"_q).toObject();
		for (auto i = buttons.begin(); i != buttons.end(); ++i) {
			const auto object = i.value().toObject();
			auto button = Content::ReadButton(object, Extera::Text(u"Открыть"_q, u"Open"_q));
			if (!button.url.isEmpty() || !object.value(u"show"_q).toBool(true)) {
				data.buttons[i.key()] = std::move(button);
			}
		}
		const auto extras = secret.value(u"extras"_q).toObject();
		for (auto i = extras.begin(); i != extras.end(); ++i) {
			const auto key = i.key().toLongLong();
			const auto extra = i.value().toObject();
			const auto project = extra.value(u"project"_q).toString().trimmed();
			if (!project.isEmpty()) {
				data.extraProject[key] = project;
			}
			if (extra.value(u"hideDefaultButton"_q).toBool()) {
				data.hideDefaultButton.emplace(key);
			}
			auto own = Content::PersonalButtons(extra, project.isEmpty()
				? Extera::Text(u"Открыть"_q, u"Open"_q)
				: project);
			if (!own.empty()) {
				data.extraButtons[key] = std::move(own);
			}
		}
		const auto support = secret.value(u"support"_q).toObject();
		data.support.note = support.value(u"note"_q).toString().trimmed();
		data.support.amount = support.value(u"amount"_q).toString().trimmed();
		data.support.amountRub = support.value(u"amountRub"_q).toDouble();
		data.support.tonRub = support.value(u"tonRub"_q).toDouble();
		data.support.contact = support.value(u"contact"_q).toString().trimmed();
		for (const auto &item : support.value(u"items"_q).toArray()) {
			const auto object = item.toObject();
			const auto name = object.value(u"name"_q).toString().trimmed();
			const auto url = object.value(u"url"_q).toString().trimmed();
			if (!name.isEmpty() && !url.isEmpty()) {
				data.support.items.push_back({ name, url });
				data.supportEmoji.push_back(
					object.value(u"emoji"_q).toString().trimmed());
			}
		}
	}
	const auto trust = secretTrust;
	for (const auto &value : trust.value(u"sources"_q).toArray()) {
		data.trustedSources.emplace(IdFromJson(value.toObject().value(u"id"_q)));
	}
	for (const auto &value : trust.value(u"plugins"_q).toArray()) {
		data.verifiedPlugins.emplace(
			value.toObject().value(u"sha256"_q).toString().toLower());
	}
	Instance().data = std::move(data);
	ResolveAll();
	Changed();
	return true;
}

void Refresh() {
	auto &state = Instance();
	if (!state.manager || state.requested || !Enabled()) {
		return;
	}
	const auto url = ListUrl();
	if (url.isEmpty()) {
		return;
	}
	state.requested = true;
	auto request = QNetworkRequest(QUrl(url));
	request.setRawHeader("Accept", "application/json");
	request.setRawHeader("User-Agent", "HeartGram");
	if (!state.etag.isEmpty()) {
		request.setRawHeader("If-None-Match", state.etag);
	}
	const auto reply = state.manager->get(request);
	QObject::connect(reply, &QNetworkReply::finished, [=] {
		reply->deleteLater();
		auto &state = Instance();
		state.requested = false;
		if (state.refreshPending) {
			state.refreshPending = false;
			Refresh();
			return;
		}
		const auto status = reply->attribute(
			QNetworkRequest::HttpStatusCodeAttribute).toInt();
		if (reply->error() != QNetworkReply::NoError || status != 200) {
			return; // 304 (unchanged) and failures keep what we have.
		}
		const auto body = reply->readAll();
		if (!Apply(body)) {
			return;
		}
		state.etag = reply->rawHeader("ETag");
		auto file = QFile(CachePath());
		if (file.open(QIODevice::WriteOnly)) {
			file.write(body);
		}
		auto tag = QFile(EtagPath());
		if (tag.open(QIODevice::WriteOnly)) {
			tag.write(state.etag);
		}
	});
}

void RefreshAfterEdit() {
	auto &state = Instance();
	state.etag.clear();
	if (state.requested) {
		state.refreshPending = true;
	} else {
		Refresh();
	}
	// The distributed list may still be cached for 30 seconds.
	QTimer::singleShot(32000, state.manager, [] { Refresh(); });
}

} // namespace

bool Enabled() {
	return true;
}

QString Project() {
	return Instance().data.project;
}

SupportBlock Support() {
	const auto &data = Instance().data;
	auto result = data.support;
	for (auto i = 0; i != int(result.items.size()); ++i) {
		const auto &ref = data.supportEmoji[i];
		const auto j = Instance().resolved.find(ref);
		result.items[i].emojiId = IsNumber(ref)
			? DocumentId(ref.toULongLong())
			: (j != end(Instance().resolved)) ? j->second : DocumentId();
	}
	return result;
}

bool IsTrustedPluginSource(not_null<PeerData*> peer) {
	const auto key = KeyFor(peer);
	return key && Instance().data.trustedSources.contains(key);
}

bool IsVerifiedPlugin(const QString &sha256) {
	return Instance().data.verifiedPlugins.contains(sha256.toLower());
}

rpl::producer<> Updated() {
	return UpdatesStream().events();
}

void Start() {
	auto &state = Instance();
	if (state.started) {
		return;
	}
	state.started = true;
	auto cached = QFile(CachePath());
	if (cached.open(QIODevice::ReadOnly)) {
		Apply(cached.readAll());
	}
	auto tag = QFile(EtagPath());
	if (tag.open(QIODevice::ReadOnly)) {
		state.etag = tag.readAll().trimmed();
	}
	state.manager = new QNetworkAccessManager(qApp);
	state.timer = new QTimer(state.manager);
	QObject::connect(state.timer, &QTimer::timeout, [] { Refresh(); });
	state.timer->start(kRefreshInterval);
	Refresh();
	Core::App().domain().activeSessionValue(
	) | rpl::on_next([](Main::Session *session) {
		Instance().session = session;
		Instance().pending.clear();
		if (session) {
			ResolveAll();
			NotifyPeers();
		}
	}, Lifetime());
}

base::flat_map<DocumentId, QColor> &SparkColors() {
	static auto result = base::flat_map<DocumentId, QColor>();
	return result;
}

QColor SparkColor(DocumentId id) {
	const auto &colors = SparkColors();
	const auto i = colors.find(id);
	return (i != colors.end()) ? i->second : QColor(0xFF, 0x5C, 0x7A);
}

std::optional<Badge> For(not_null<PeerData*> peer) {
	if (!Enabled()) {
		return std::nullopt;
	}
	const auto key = KeyFor(peer);
	if (!key) {
		return std::nullopt;
	}
	const auto &data = Instance().data;
	const auto i = data.entries.find(key);
	if (i == end(data.entries)) {
		return std::nullopt;
	}
	const auto emojiId = EmojiIdFor(RefFor(key, i->second));
	SparkColors()[emojiId] = i->second.owner
		? QColor(0xFF, 0x6F, 0xA3)
		: (i->second.kind == Kind::Developer)
		? QColor(0xFF, 0x4D, 0x8D)
		: (i->second.kind == Kind::Official)
		? QColor(0x6A, 0xA8, 0xFF)
		: (i->second.kind == Kind::Supporter)
		? QColor(0xFF, 0xC2, 0x47)
		: QColor(0xFF, 0x5C, 0x5C);
	return Badge{
		.kind = i->second.kind,
		.owner = i->second.owner,
		.emojiId = emojiId,
	};
}

rpl::producer<Info::Profile::Badge::Content> BadgeContent(
		not_null<PeerData*> peer) {
	const auto compute = [=] {
		const auto badge = For(peer);
		return badge
			? Info::Profile::Badge::Content{
				.badge = Info::Profile::BadgeType::ExteraCustom,
				.emojiStatusId = EmojiStatusId{ .documentId = badge->emojiId },
			}
			: Info::Profile::Badge::Content();
	};
	return rpl::single(rpl::empty) | rpl::then(
		Updated()
	) | rpl::map(compute) | rpl::distinct_until_changed();
}

DocumentId LevelEmoji(Kind kind) {
	const auto &data = Instance().data;
	const auto i = data.emoji.find(LevelName(kind, false));
	return EmojiIdFor((i != data.emoji.end()) ? i->second : QString());
}

Fn<void()> ClickHandler(not_null<PeerData*> peer) {
	return [=] {
		const auto window = Core::App().activeWindow();
		if (const auto controller = window
				? window->sessionController()
				: nullptr) {
			ShowAbout(controller, peer);
		}
	};
}

namespace {

void ShowSupport(
		not_null<Window::SessionController*> controller,
		Fn<void(not_null<Ui::GenericBox*>)> addBadge) {
	const auto support = Support();
	auto rubles = support.amount;
	auto ton = QString();
	if (support.amountRub > 0.) {
		const auto value = (support.amountRub == std::floor(support.amountRub))
			? QString::number(qint64(support.amountRub))
			: QString::number(support.amountRub, 'f', 2);
		rubles = value + QChar(0x20BD);
		if (support.tonRub > 0.) {
			// round up, so a payment never falls a little short
			ton = QString::number(
				std::ceil(support.amountRub / support.tonRub * 100.) / 100.,
				'f',
				2);
		}
	}
	controller->show(Box(
		Ui::FillProjectDonateInfoBox,
		controller,
		rubles,
		ton,
		support.contact,
		std::move(addBadge)));
}

[[nodiscard]] bool IsNameChar(QChar c) {
	return (c.isLetterOrNumber() && c.unicode() < 128) || (c == QChar('_'));
}

// WHY: custom badge texts come from the owner of the badge as **bold**,
// [label](url), @username and plain links; a toast does not parse them
// itself, so they are turned into entities here to be clickable.
void AppendBadgeMarkup(TextWithEntities &result, const QString &text, bool allowLinks = true) {
	auto i = 0;
	const auto n = int(text.size());
	const auto addLink = [&](const QString &label, const QString &url) {
		const auto offset = int(result.text.size());
		result.text.append(label);
		result.entities.push_back(EntityInText(
			EntityType::CustomUrl,
			offset,
			int(label.size()),
			url));
	};
	while (i < n) {
		const auto c = text[i];
		if (c == QChar('*') && text.mid(i, 2) == u"**"_q) {
			const auto end = text.indexOf(u"**"_q, i + 2);
			if (end > i + 2) {
				const auto offset = int(result.text.size());
				AppendBadgeMarkup(result, text.mid(i + 2, end - i - 2), allowLinks);
				result.entities.push_back(EntityInText(
					EntityType::Bold,
					offset,
					int(result.text.size()) - offset));
				i = end + 2;
				continue;
			}
		} else if (allowLinks && c == QChar('[')) {
			const auto mid = text.indexOf(u"]("_q, i + 1);
			const auto end = (mid > 0) ? text.indexOf(')', mid + 2) : -1;
			if (mid > i + 1 && end > mid + 2) {
				const auto url = Content::Link(text.mid(mid + 2, end - mid - 2));
				if (!url.isEmpty()) {
					addLink(text.mid(i + 1, mid - i - 1), url);
					i = end + 1;
					continue;
				}
			}
		} else if (allowLinks && c == QChar('@')
			&& (i == 0 || !IsNameChar(text[i - 1]))) {
			auto end = i + 1;
			while (end < n && IsNameChar(text[end])) {
				++end;
			}
			if (end - i - 1 >= 4) {
				const auto name = text.mid(i + 1, end - i - 1);
				addLink(u"@"_q + name, u"https://t.me/"_q + name);
				i = end;
				continue;
			}
		} else if (allowLinks
			&& (text.mid(i, 8) == u"https://"_q || text.mid(i, 7) == u"http://"_q)) {
			auto end = i;
			while (end < n && !text[end].isSpace()) {
				++end;
			}
			auto url = text.mid(i, end - i);
			while (!url.isEmpty() && QStringLiteral(".,;:!?)").contains(url.back())) {
				url.chop(1);
				--end;
			}
			addLink(url, url);
			i = end;
			continue;
		}
		result.text.append(c);
		++i;
	}
}

[[nodiscard]] TextWithEntities BadgeCaption(
		QString text,
		const QString &name,
		const QString &project,
		int number) {
	auto result = TextWithEntities();
	const auto serial = number ? QString::number(number) : QString();
	text = Content::Decode(text);
	text.replace(u"{name}"_q, u"**"_q + name + u"**"_q);
	text.replace(u"{project}"_q, u"**"_q + project + u"**"_q);
	text.replace(u"{number}"_q, serial);
	text.replace(u"{no}"_q, serial);
	AppendBadgeMarkup(result, text);
	return result;
}

Ui::SettingsButton *BadgeAction(not_null<Ui::GenericBox*> box, QString text) {
	return box->addRow(object_ptr<Ui::SettingsButton>(
		box, rpl::single(std::move(text)), st::settingsButtonNoIcon), QMargins());
}

class BadgePreview final : public Ui::AbstractButton {
public:
	explicit BadgePreview(QWidget *parent)
	: Ui::AbstractButton(parent)
	, _caption(this, st::starrefCenteredText) {
		setPointerCursor(true);
		setAccessibleName(Extera::Text(u"Выбрать эмодзи"_q, u"Choose emoji"_q));
		_caption.setAttribute(Qt::WA_TransparentForMouseEvents);
	}

	void setPreview(Main::Session &session, DocumentId id, const TextWithEntities &text) {
		if (_id != id) {
			_id = id;
			_emoji = session.data().customEmojiManager().create(
				id, [=] { update(); }, Data::CustomEmojiSizeTag::Isolated, style::ConvertScale(72));
		}
		_caption.setMarkedText(text, Core::TextContext({ .session = &session }));
		resizeToWidth(width());
		update();
	}

private:
	int resizeGetHeight(int w) override {
		const auto gap = style::ConvertScale(14);
		const auto top = style::ConvertScale(98);
		_caption.resizeToWidth(std::max(1, w - 2 * gap));
		_caption.move((w - _caption.width()) / 2, top);
		return top + _caption.height() + gap;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = QPainter(this);
		p.setRenderHint(QPainter::Antialiasing);
		p.setPen(Qt::NoPen);
		p.setBrush(st::windowBgOver->c);
		const auto radius = style::ConvertScale(20);
		p.drawRoundedRect(rect(), radius, radius);
		const auto center = QPoint(width() / 2, style::ConvertScale(49));
		const auto accent = st::activeButtonBg->c;
		p.setBrush(accent);
		for (const auto offset : { QPoint(-66, -17), QPoint(59, -24), QPoint(74, 9), QPoint(-52, 18) }) {
			const auto at = center + QPoint(style::ConvertScale(offset.x()), style::ConvertScale(offset.y()));
			const auto r = style::ConvertScale(offset.y() < 0 ? 5 : 3);
			auto star = QPainterPath();
			star.moveTo(at.x(), at.y() - r);
			star.quadTo(at, at + QPoint(r, 0));
			star.quadTo(at, at + QPoint(0, r));
			star.quadTo(at, at - QPoint(r, 0));
			star.quadTo(at, at - QPoint(0, r));
			p.drawPath(star);
		}
		if (_emoji) {
			const auto half = style::ConvertScale(72) / 2;
			p.save();
			_emoji->paint(p, {
				.textColor = st::windowFg->c,
				.now = crl::now(),
				.position = center - QPoint(half, half),
			});
			p.restore();
		}
		const auto pencil = center + QPoint(style::ConvertScale(29), style::ConvertScale(25));
		const auto r = style::ConvertScale(14);
		p.setBrush(isOver() ? st::activeButtonBgOver->c : accent);
		p.drawEllipse(pencil, r, r);
		st::menuIconEdit.paintInCenter(p, QRect(pencil - QPoint(r, r), QSize(2 * r, 2 * r)),
			st::activeButtonFg->c);
	}

	Ui::FlatLabel _caption;
	DocumentId _id = 0;
	std::unique_ptr<Ui::Text::CustomEmoji> _emoji;
};

// One instance per open editor. Its network replies and temporary session
// belong to this dialog only, never to the public badge list or settings.
class BadgeEditor final : public QObject {
public:
	BadgeEditor(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller,
		QString project,
		QString fallback,
		int number)
	: QObject(box.get())
	, _box(box)
	, _controller(base::make_weak(controller.get()))
	, _account(controller->session().userId())
	, _project(std::move(project))
	, _fallback(std::move(fallback))
	, _number(number) {
		auto title = Extera::Text(u"Мой значок"_q, u"My badge"_q);
		if (number > 0) {
			title += u"   #"_q + QString::number(number);
		}
		_box->setTitle(rpl::single(std::move(title)));
		_box->setWidth(st::boxWideWidth);
		_box->setCloseByOutsideClick(false);
		_box->addButton(tr::lng_cancel(), [=] {
			if (!_saving) {
				_box->closeBox();
			}
		});
		_status = _box->addRow(object_ptr<Ui::FlatLabel>(_box, st::defaultSubTextLabel));
		_retry = _box->addLeftButton(rpl::single(Extera::Text(u"Повторить"_q, u"Retry"_q)),
			[=] { start(); });
		_box->boxClosing() | rpl::on_next([=] { _closed = true; }, _box->lifetime());
		start();
	}

private:
	using Response = Fn<void(int, QJsonObject)>;

	bool active() const {
		return !_closed && _controller && _controller->session().userId() == _account;
	}

	void request(QByteArray method, QString path, QJsonObject body, Response done) {
		const auto url = _base.resolved(QUrl(path));
		if (!Content::SameOrigin(_base, url)) {
			done(0, {});
			return;
		}
		auto req = QNetworkRequest(url);
		req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
		req.setTransferTimeout(15000);
		req.setRawHeader("Accept", "application/json");
		if (!_token.isEmpty() && path == u"/api/ext/self"_q) {
			req.setRawHeader("Authorization", "Bearer " + _token);
		}
		const auto data = QJsonDocument(body).toJson(QJsonDocument::Compact);
		req.setRawHeader("Content-Type", "application/json; charset=utf-8");
		const auto reply = (method == "GET") ? _network.get(req)
			: (method == "DELETE") ? _network.deleteResource(req)
			: _network.sendCustomRequest(req, method, data);
		QObject::connect(reply, &QNetworkReply::finished, this, [=] {
			reply->deleteLater();
			if (!active()) {
				return;
			}
			const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
			done(code, QJsonDocument::fromJson(reply->readAll()).object());
		});
	}

	void error(int code) {
		_box->showLoading(false);
		_status->setText((code == 403)
			? Extera::Text(u"Для этого аккаунта редактирование недоступно."_q,
				u"This account cannot edit its badge."_q)
			: (code == 429)
			? Extera::Text(u"Слишком много попыток. Попробуйте позже."_q,
				u"Too many attempts. Try later."_q)
			: Extera::Text(u"Не удалось открыть редактор. Проверьте подключение."_q,
				u"Could not open the editor. Check your connection."_q));
		_retry->setVisible(code != 403);
	}

	void start() {
		if (!active()) {
			return;
		}
		_token.clear();
		_retry->hide();
		_box->showLoading(true);
		_status->setText(Extera::Text(u"Проверяем доступ через Telegram…"_q,
			u"Checking access with Telegram…"_q));
		request("GET", u"/api/ext/auth/config"_q, {}, [=](int code, QJsonObject config) {
			const auto bot = config.value(u"botUsername"_q).toString();
			const auto web = config.value(u"webAppUrl"_q).toString();
			if (code != 200 || bot.isEmpty() || !Content::SameOrigin(_base, QUrl(web))) {
				error(code);
				return;
			}
			auto &api = _controller->session().api();
			api.request(MTPcontacts_ResolveUsername(
				MTP_flags(0), MTP_string(bot), MTP_string()
			)).done(crl::guard(this, [=](const MTPcontacts_ResolvedPeer &result) {
				if (!active()) {
					return;
				}
				auto &data = _controller->session().data();
				data.processUsers(result.data().vusers());
				const auto peer = data.peerLoaded(peerFromMTP(result.data().vpeer()));
				if (peer && peer->isBot() && peer->asUser()) {
					webLogin(peer->asUser(), web, true);
				} else {
					error(0);
				}
			})).fail(crl::guard(this, [=] {
				if (active()) {
					error(0);
				}
			})).send();
		});
	}

	void webLogin(not_null<UserData*> bot, QString web, bool mainApp) {
		const auto failed = crl::guard(this, [=] {
			if (active()) {
				if (mainApp) {
					webLogin(bot, web, false);
				} else {
					error(0);
				}
			}
		});
		const auto resolved = crl::guard(this, [=](const MTPWebViewResult &result) {
			if (!active()) {
				return;
			}
			const auto proof = Content::InitData(_base, QUrl(qs(result.data().vurl())));
			if (proof.isEmpty()) {
				failed();
				return;
			}
			request("POST", u"/api/ext/auth/webapp"_q, { { u"initData"_q, proof } },
				[=](int code, QJsonObject auth) {
					const auto user = auth.value(u"user"_q).toObject();
					const auto token = auth.value(u"token"_q).toString().toLatin1();
					if (code != 200 || token.isEmpty() || token.contains('\r') || token.contains('\n')
							|| IdFromJson(user.value(u"id"_q)) != qint64(_account.bare)) {
						error(code);
						return;
					}
					_token = token;
					request("GET", u"/api/ext/self"_q, {}, [=](int status, QJsonObject self) {
						if (status != 200 || IdFromJson(self.value(u"id"_q)) != qint64(_account.bare)) {
							error(status);
							return;
						}
						build(self);
					});
				});
		});
		auto &api = _controller->session().api();
		if (mainApp) {
			api.request(MTPmessages_RequestMainWebView(
				MTP_flags(0), bot->input(), bot->inputUser(), MTP_string(),
				MTP_dataJSON(MTP_string()), MTP_string(u"tdesktop"_q)
			)).done(resolved).fail(failed).send();
		} else {
			api.request(MTPmessages_RequestSimpleWebView(
				MTP_flags(MTPmessages_RequestSimpleWebView::Flag::f_url),
				bot->inputUser(), MTP_string(web), MTP_string(),
				MTP_dataJSON(MTP_string()), MTP_string(u"tdesktop"_q)
			)).done(resolved).fail(failed).send();
		}
	}

	void build(const QJsonObject &self) {
		_box->showLoading(false);
		_box->clearButtons();
		const auto edit = self.value(u"edit"_q).toObject();
		const auto defaults = self.value(u"default"_q).toObject();
		_original = Content::Decode(edit.value(u"caption"_q).toString());
		_emoji = _originalEmoji = edit.value(u"emoji"_q).toString();
		_defaultEmoji = defaults.value(u"emoji"_q).toString();
		if (const auto text = defaults.value(u"caption"_q).toString(); !text.isEmpty()) {
			_fallback = text;
		}
		_limit = std::clamp(self.value(u"limits"_q).toObject()
			.value(u"captionMax"_q).toInt(200), 1, 4096);
		_status->setText(QString());
		_status->hide();
		_box->addTopButton(st::boxTitleClose, [=] {
			if (!_saving) {
				_box->closeBox();
			}
		});
		_preview = _box->addRow(object_ptr<BadgePreview>(_box));
		_preview->setClickedCallback([=] {
			if (!active() || _saving) {
				return;
			}
			ShowStickerPackPicker(_controller->uiShow(), Data::StickersType::Emoji,
				crl::guard(this, [=](not_null<DocumentData*> document) {
					if (active() && !_saving) {
						_emoji = QString::number(document->id);
						updatePreview();
					}
				}));
		});
		_box->addSkip(style::ConvertScale(12));
		const auto heading = _box->addRow(object_ptr<Ui::FixedHeightWidget>(
			_box, style::ConvertScale(28)));
		const auto label = Ui::CreateChild<Ui::FlatLabel>(heading,
			Extera::Text(u"Подпись"_q, u"Caption"_q));
		_counter = Ui::CreateChild<Ui::FlatLabel>(heading, st::defaultSubTextLabel);
		rpl::combine(heading->widthValue(), _counter->widthValue()
		) | rpl::on_next([=](int w, int) {
			label->moveToLeft(0, 0, w);
			_counter->moveToRight(0, 0, w);
		}, heading->lifetime());
		_field = _box->addRow(object_ptr<Ui::InputField>(
			_box, st::badgeCaptionField, Ui::InputField::Mode::MultiLine,
			rpl::single(Extera::Text(u"Оставьте пустым для стандартной подписи"_q,
				u"Leave blank for the default caption"_q)), _original));
		_field->setSubmitSettings(Ui::InputField::SubmitSettings::None);
		_field->setMinHeight(style::ConvertScale(76));
		_field->setMaxHeight(style::ConvertScale(160));
		const auto tools = _box->addRow(object_ptr<Ui::FixedHeightWidget>(
			_box, style::ConvertScale(42)));
		auto left = 0;
		const auto tool = [&](QString title, Fn<void()> callback) {
			const auto button = Ui::CreateChild<Ui::RoundButton>(
				tools, rpl::single(std::move(title)), st::defaultBoxButton);
			button->moveToLeft(left, (tools->height() - button->height()) / 2);
			left += button->width();
			button->setClickedCallback(std::move(callback));
		};
		tool(Extera::Text(u"Жирный"_q, u"Bold"_q), [=] {
			insert(_field->textCursor(), u"**"_q, u"**"_q);
		});
		tool(Extera::Text(u"Ссылка"_q, u"Link"_q), [=] { link(); });
		tool(u"@"_q, [=] { insert(_field->textCursor(), u"@"_q, QString()); });
		_tools = tools;
		_box->addRow(object_ptr<Ui::FlatLabel>(_box,
			Extera::Text(u"Подпись видна всем, кто откроет значок."_q,
				u"Anyone who opens your badge can see the caption."_q), st::defaultSubTextLabel));
		_save = _box->addButton(tr::lng_settings_save(), [=] { save(); }, st::defaultActiveButton);
		_reset = _box->addLeftButton(rpl::single(Extera::Text(u"Сбросить"_q, u"Reset"_q)), [=] {
			if (!_saving) {
				if (_undoReset) {
					const auto previous = std::move(*_undoReset);
					_undoReset.reset();
					_emoji = previous.first;
					_field->setText(previous.second);
				} else {
					_undoReset = std::make_pair(_emoji, _field->getLastText());
					_emoji.clear();
					_field->setText(QString());
				}
				updatePreview();
			}
		});
		_field->changes() | rpl::on_next([=] { updatePreview(); }, _field->lifetime());
		Resolve(_defaultEmoji);
		Updated() | rpl::on_next([=] { updatePreview(); }, _box->lifetime());
		updatePreview();
		_field->setFocus();
	}

	void insert(QTextCursor cursor, QString prefix, QString suffix, QString placeholder = {}) {
		if (!active() || _saving || !_field) {
			return;
		}
		const auto start = cursor.selectionStart();
		auto end = cursor.selectionEnd();
		cursor.beginEditBlock();
		if (start == end && !placeholder.isEmpty()) {
			cursor.insertText(placeholder);
			end = cursor.position();
		}
		cursor.setPosition(end);
		cursor.insertText(suffix);
		cursor.setPosition(start);
		cursor.insertText(prefix);
		cursor.endEditBlock();
		cursor.setPosition(end + int(prefix.size()), QTextCursor::KeepAnchor);
		_field->setTextCursor(cursor);
		_field->setFocus();
	}

	void link() {
		if (!active() || _saving) {
			return;
		}
		const auto cursor = _field->textCursor();
		_controller->show(Box([=](not_null<Ui::GenericBox*> box) {
			box->setTitle(rpl::single(Extera::Text(u"Ссылка"_q, u"Link"_q)));
			const auto url = box->addRow(object_ptr<Ui::InputField>(
				box, st::defaultInputField, Ui::InputField::Mode::SingleLine,
				rpl::single(u"https://…"_q)));
			box->setFocusCallback([=] { url->setFocus(); });
			const auto apply = crl::guard(this, [=] {
				const auto value = Content::Link(url->getLastText());
				if (value.isEmpty() || value.contains(')')) {
					url->showError();
					return;
				}
				insert(cursor, u"["_q, u"]("_q + value + u")"_q,
					Extera::Text(u"ссылка"_q, u"link"_q));
				box->closeBox();
			});
			box->addButton(tr::lng_settings_save(), apply);
			box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
			url->submits() | rpl::on_next([=] { apply(); }, url->lifetime());
		}));
	}

	void updatePreview() {
		if (!active()) {
			return;
		}
		const auto &raw = _field->getLastText();
		const auto caption = raw.trimmed();
		const auto ref = _emoji.isEmpty() ? _defaultEmoji : _emoji;
		auto &session = _controller->session();
		_preview->setPreview(session, EmojiIdFor(ref), BadgeCaption(
			caption.isEmpty() ? _fallback : caption, session.user()->name(), _project, _number));
		_counter->setText(QString::number(raw.size()) + u" / "_q + QString::number(_limit));
		_save->setDisabled(_saving || raw.size() > _limit
			|| (caption == _original.trimmed() && _emoji == _originalEmoji));
		if (!raw.isEmpty() || !_emoji.isEmpty()) {
			_undoReset.reset();
		}
		if (_showUndo != _undoReset.has_value()) {
			_showUndo = _undoReset.has_value();
			_reset->setText(rpl::single(_showUndo
				? Extera::Text(u"Вернуть"_q, u"Undo"_q)
				: Extera::Text(u"Сбросить"_q, u"Reset"_q)));
		}
		_reset->setDisabled(_saving || (!_undoReset && raw.isEmpty() && _emoji.isEmpty()));
		_preview->setDisabled(_saving);
		_tools->setEnabled(!_saving);
	}

	void save() {
		if (!active() || _saving || _field->getLastText().size() > _limit
				|| (_field->getLastText().trimmed() == _original.trimmed() && _emoji == _originalEmoji)) {
			return;
		}
		const auto caption = Content::Encode(_field->getLastText());
		const auto reset = caption.isEmpty() && _emoji.isEmpty();
		_saving = true;
		_field->setEnabled(false);
		_box->setCloseByEscape(false);
		_box->showLoading(true);
		updatePreview();
		request(reset ? "DELETE" : "PUT", u"/api/ext/self"_q,
			{ { u"caption"_q, caption }, { u"emoji"_q, _emoji } },
			[=](int code, QJsonObject result) {
				_saving = false;
				_box->showLoading(false);
				_box->setCloseByEscape(true);
				if (code != 200 || IdFromJson(result.value(u"id"_q)) != qint64(_account.bare)) {
					_field->setEnabled(true);
					updatePreview();
					_controller->showToast((code == 401 || code == 403)
						? Extera::Text(u"Проверьте доступ и откройте редактор заново."_q,
							u"Check your access and reopen the editor."_q)
						: (code == 400)
						? Extera::Text(u"Проверьте подпись и ссылки."_q, u"Check the caption and links."_q)
						: Extera::Text(u"Не удалось сохранить. Попробуйте позже."_q,
							u"Could not save. Try again later."_q));
					return;
				}
				RefreshAfterEdit();
				_controller->showToast(reset
					? Extera::Text(u"Значок сброшен"_q, u"Badge reset"_q)
					: Extera::Text(u"Значок сохранён"_q, u"Badge saved"_q));
				_box->closeBox();
			});
	}

	const not_null<Ui::GenericBox*> _box;
	const base::weak_ptr<Window::SessionController> _controller;
	const UserId _account;
	const QString _project;
	QString _fallback;
	const int _number;
	const QUrl _base = QUrl(ListUrl());
	QNetworkAccessManager _network;
	QByteArray _token;
	Ui::FlatLabel *_status = nullptr;
	BadgePreview *_preview = nullptr;
	Ui::FlatLabel *_counter = nullptr;
	Ui::FixedHeightWidget *_tools = nullptr;
	Ui::InputField *_field = nullptr;
	QPointer<Ui::RoundButton> _retry, _save, _reset;
	QString _original, _originalEmoji, _emoji, _defaultEmoji;
	std::optional<std::pair<QString, QString>> _undoReset;
	int _limit = 200;
	bool _showUndo = false;
	bool _saving = false;
	bool _closed = false;
};

} // namespace

void ShowDonateInfo(not_null<Window::SessionController*> controller) {
	ShowSupport(controller, nullptr);
}

void ShowAbout(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer) {
	const auto key = KeyFor(peer);
	const auto &data = Instance().data;
	const auto i = data.entries.find(key);
	if (i == end(data.entries)) {
		return;
	}
	const auto level = LevelName(i->second.kind, i->second.owner);
	const auto custom = data.customText.find(key);
	const auto hasCustom = (custom != end(data.customText))
		&& !custom->second.isEmpty();
	const auto levelProject = [&] {
		if (const auto e = data.extraProject.find(key);
			e != data.extraProject.end()) {
			return e->second;
		}
		const auto j = data.projects.find(level);
		if (j != data.projects.end() && !j->second.isEmpty()) {
			return j->second;
		}
		const auto fallback = DefaultProject(level);
		return fallback.isEmpty() ? data.project : fallback;
	}();
	const auto number = data.numbers.value(QString::number(key)).toInt();
	const auto fallback = data.texts.contains(level) ? data.texts.at(level) : DefaultText(level);
	auto buttons = std::vector<Content::Button>();
	if (const auto j = data.extraButtons.find(key); j != data.extraButtons.end()) {
		buttons = j->second;
	}
	const auto standard = data.buttons.find(level);
	const auto allowDefault = !data.hideDefaultButton.contains(key)
		&& (standard == data.buttons.end() || !standard->second.url.isEmpty());
	if (allowDefault && standard != data.buttons.end()) {
		const auto &action = standard->second;
		if (std::none_of(buttons.begin(), buttons.end(), [&](const Content::Button &button) {
			return button.url == action.url;
		})) {
			buttons.push_back(action);
		}
	} else if (allowDefault && buttons.empty() && !hasCustom && !data.bot.isEmpty()
			&& level == u"client"_q) {
		const auto link = Content::Link(u"https://t.me/"_q + data.bot);
		if (!link.isEmpty()) {
			buttons.push_back({ Extera::Text(u"Открыть бота"_q, u"Open bot"_q), link });
		}
	}
	const auto editable = peer->isSelf() && (&peer->session() == &controller->session())
		&& (i->second.owner || i->second.kind == Kind::Developer
			|| i->second.kind == Kind::Supporter);
	const auto edit = [weak = base::make_weak(controller.get()), levelProject, fallback, number] {
		if (const auto window = weak.get()) {
			window->show(Box([=](not_null<Ui::GenericBox*> editor) {
				new BadgeEditor(editor, window, levelProject, fallback, number);
			}));
		}
	};
	auto caption = BadgeCaption(hasCustom ? custom->second : fallback,
		peer->name(), levelProject, number);
	const auto emoji = EmojiIdFor(RefFor(key, i->second));
	const auto editText = Extera::Text(u"Изменить"_q, u"Edit"_q);
	if (i->second.kind == Kind::Supporter && !i->second.owner) {
		ShowSupport(controller, [=](not_null<Ui::GenericBox*> box) {
			auto text = Ui::Text::SingleCustomEmoji(Data::SerializeCustomEmojiId(emoji));
			text.append(u"  "_q).append(caption);
			const auto label = box->addRow(object_ptr<Ui::FlatLabel>(box, st::starrefCenteredText));
			label->setMarkedText(text, Core::TextContext({ .session = &controller->session() }));
			if (editable) {
				BadgeAction(box, Extera::Text(u"Изменить значок"_q, u"Edit badge"_q))
					->setClickedCallback(edit);
			}
			for (const auto &button : buttons) {
				BadgeAction(box, button.text)->setClickedCallback([url = button.url] {
					UrlClickHandler::Open(url);
				});
			}
		});
		return;
	}

	// Reserve the right edge for one short action. Other links stay in
	// the caption, including labels too long for the narrow toast.
	auto action = QString();
	auto callback = Fn<void()>();
	if (editable) {
		action = editText;
		callback = edit;
	}
	for (const auto &button : buttons) {
		if (action.isEmpty() && st::historyPremiumViewSet.style.font->width(button.text)
				<= st::exteraBadgeToast.maxWidth / 3) {
			action = button.text;
			callback = [url = button.url] { UrlClickHandler::Open(url); };
		} else {
			caption.append(u"\n"_q).append(Ui::Text::Link(button.text, button.url));
		}
	}
	const auto interactive = !action.isEmpty() || std::any_of(
		caption.entities.begin(), caption.entities.end(), [](const EntityInText &entity) {
			return entity.type() == EntityType::CustomUrl;
		});
	auto config = Ui::Toast::Config{
		.text = std::move(caption),
		.textContext = Core::TextContext({ .session = &controller->session() }),
		.iconContent = HeartGramBadgeToastIcon(peer, Info::Profile::Badge::Content{
			.badge = Info::Profile::BadgeType::ExteraCustom,
			.emojiStatusId = EmojiStatusId{ .documentId = emoji },
		}),
		.st = &st::exteraBadgeToast,
		.adaptive = true,
		.duration = (interactive ? 9 : 4) * crl::time(1000),
	};
	if (callback) {
		Ayu::Ui::ShowToastWithAction(std::move(config), action, std::move(callback));
	} else {
		controller->showToast(std::move(config));
	}
}

} // namespace ProjectBadges
