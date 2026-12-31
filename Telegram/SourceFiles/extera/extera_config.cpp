#include "extera/extera_config.h"
#include "extera/extera_settings_backup.h"

#include "ayu/ayu_settings.h"
#include "ayu/ayu_ui_settings.h"

#include <array>
#include <QtCore/QHash>
#include <QtCore/QJsonDocument>
#include <QtCore/QFile>
#include <QtWidgets/QApplication>
#include <QtWidgets/QWidget>

namespace style::internal {
void SetHeartGramIconPack(const QJsonObject &pack);
} // namespace style::internal

namespace Extera {
namespace {

void ApplyInterfaceIcons(int index) {
	const auto names = std::array{
		"", "solar", "remix", "lucide", "tabler", "phosphor", "phosphor_fill", "phosphor_duotone"
	};
	auto pack = QJsonObject();
	if (index > 0 && index < int(names.size())) {
		auto file = QFile(u":/gui/heartgram/icons/"_q + QString::fromLatin1(names[index]) + u".json"_q);
		if (file.open(QIODevice::ReadOnly)) {
			pack = QJsonDocument::fromJson(file.readAll()).object();
		}
	}
	style::internal::SetHeartGramIconPack(pack);
}

constexpr auto kSaveDelay = crl::time(1000);

[[nodiscard]] const QJsonObject &Defaults() {
	static const auto result = Seasonal::WithDefaults(QJsonObject{
		{ u"translate_button"_q, true },
		{ u"translate_chats"_q, false },
		{ u"translate_provider"_q, 0 },
		{ u"disable_number_rounding"_q, false },
		{ u"time_with_seconds"_q, false },
		{ u"filter_zalgo"_q, true },
		{ u"download_boost"_q, 0 },
		{ u"upload_boost"_q, false },
		{ u"relative_last_seen"_q, false },
		{ u"approx_last_seen"_q, true },
		{ u"hide_phone"_q, false },
		{ u"show_id_dc"_q, 0 },

		{ u"avatar_corners"_q, 28 },
		{ u"single_corner_radius"_q, true },
		{ u"hide_status"_q, false },
		{ u"hide_stories"_q, false },
		{ u"sender_mini_avatars"_q, false },
		{ u"folder_title_style"_q, 0 },
		{ u"folder_counter"_q, 0 },
		{ u"hide_all_chats"_q, false },
		{ u"streamer_mask"_q, false },
		{ u"streamer_full"_q, false },
		{ u"streamer_folders"_q, false },
		{ u"menu_order"_q, QString() },
		{ u"menu_hidden"_q, QString() },
		{ u"drawer_migrated"_q, false },
		{ u"clean_links"_q, true },
		{ u"glow_opacity"_q, 55 },
		{ u"glow_softness"_q, 14 },
		{ u"glow_roundness"_q, 18 },
		{ u"monet_mode"_q, 0 },
		{ u"monet_seed"_q, QString("#8663D6") },
		{ u"monet_brightness"_q, 100 },
		{ u"monet_intensity"_q, 60 },
		{ u"wallpaper_dim"_q, 0 },
		{ u"wallpaper_tint"_q, 0 },
		{ u"wallpaper_blur"_q, false },
		{ u"wallpaper_filter"_q, 0 },
		{ u"wallpaper_intensity"_q, 100 },
		{ u"wallpaper_video"_q, QString() },
		{ u"wallpaper_effect"_q, 0 },
		{ u"wallpaper_over_messages"_q, false },
		{ u"wallpaper_in_dialogs"_q, false },
		{ u"menu_effect"_q, 4 }, // Follow Telegram's seasonal schedule.
		{ u"chat_highlight_tint"_q, QString() },
		{ u"chat_highlight_brightness"_q, 0 },
		{ u"chat_highlight_strength"_q, 60 },
		{ u"streamer_name"_q, true },
		{ u"streamer_avatar"_q, true },
		{ u"streamer_profile"_q, true },
		{ u"streamer_private"_q, true },
		{ u"streamer_channels"_q, true },
		{ u"streamer_phone"_q, 0 },
		{ u"streamer_username"_q, 0 },
		{ u"streamer_id"_q, 0 },
		{ u"streamer_private_avatar"_q, true },
		{ u"streamer_private_name"_q, true },
		{ u"streamer_private_text"_q, true },
		{ u"streamer_bots_avatar"_q, true },
		{ u"streamer_bots_name"_q, true },
		{ u"streamer_bots_text"_q, true },
		{ u"streamer_groups_avatar"_q, true },
		{ u"streamer_groups_name"_q, true },
		{ u"streamer_groups_text"_q, true },
		{ u"streamer_channels_avatar"_q, false },
		{ u"streamer_channels_name"_q, false },
		{ u"streamer_channels_text"_q, true },
		{ u"streamer_shown"_q, QString() },
		{ u"streamer_hidden"_q, QString() },
		{ u"feed_in_menu"_q, true },
		{ u"feed_wide_posts"_q, true },
		{ u"wide_posts_group"_q, true },
		{ u"feed_unread_counter"_q, true },
		{ u"feed_include_archived"_q, true },
		{ u"feed_hidden"_q, QString() },

		{ u"sticker_size"_q, 14 },
		{ u"sticker_time"_q, 0 },
		{ u"unlimited_recent_stickers"_q, false },
		{ u"hide_reactions_private"_q, false },
		{ u"hide_reactions_groups"_q, false },
		{ u"hide_reactions_channels"_q, false },
		{ u"double_click_incoming"_q, 0 },
		{ u"double_click_outgoing"_q, 0 },
		{ u"disable_notification_delay"_q, false },
		{ u"disable_telegram_ai"_q, false },
		{ u"disable_greeting_sticker"_q, false },
		{ u"comma_after_mention"_q, false },
		{ u"inline_math"_q, false },
		{ u"inline_highlights"_q, false },
		{ u"inlineMathResult"_q, false },
		{ u"inlineCurrencyRates"_q, true },
		{ u"inlineUnitConversion"_q, true },
		{ u"inlineTimeZones"_q, true },
		{ u"inlineTargetCurrency"_q, QString() },
		{ u"inlineRubTarget"_q, u"USD"_q },
		{ u"inlineMeasureSystem"_q, 0 },
		{ u"inlineDigitGrouping"_q, false },
		{ u"inlineNumberFormat"_q, 0 },
		{ u"hide_send_as"_q, false },
		{ u"remove_message_tail"_q, false },
		{ u"edited_icon"_q, false },
		{ u"typing_animation"_q, true },
		{ u"ta_duration"_q, 260 },
		{ u"ta_character"_q, 0 },
		{ u"md3_tile_background"_q, true },
		{ u"update_auto"_q, true },
		{ u"update_prerelease"_q, false },
		{ u"wsproxy_enabled"_q, false },
		{ u"wsproxy_fronting"_q, false },
		{ u"wsproxy_tcp"_q, true },
		{ u"wsproxy_port"_q, 14430 },
		{ u"wsproxy_registered_port"_q, 0 },
		{ u"wsproxy_secret"_q, QString() },
		{ u"wsproxy_dc_ips"_q, QString() },
		{ u"online_indicator"_q, false },
		{ u"forward_count"_q, false },
		{ u"hide_share_button"_q, false },
		{ u"menu_repeat"_q, false },
		{ u"menu_hidden_actions"_q, QString() },
		{ u"menu_quick_row"_q, false },
		{ u"menu_plugins"_q, 1 },
		{ u"menu_quick_items"_q, u"reply,delete,copy,edit"_q },
		{ u"menu_details"_q, true },
		{ u"always_send_hd"_q, false },
		{ u"video_seek_step"_q, 5 },
		{ u"prefer_original_quality"_q, false },
		{ u"pause_on_minimize_video"_q, false },
		{ u"pause_on_minimize_voice"_q, false },
		{ u"pause_on_minimize_round"_q, false },

		{ u"interface_icon_pack"_q, 0 },
		{ u"md3_switches"_q, true },
		{ u"md3_sliders"_q, true },
		{ u"md3_chat_list"_q, false },
		{ u"md3_tile_radius"_q, 20 },
		{ u"md3_tile_inner"_q, 6 },
		{ u"md3_tile_gap"_q, 1 },
		{ u"weak_device_mode"_q, false },
		{ u"media_glow"_q, false },
		{ u"glow_size"_q, 1 },
		{ u"md3_menus"_q, false },
		{ u"md3_menu_backing"_q, true },
		{ u"md3_menu_stagger"_q, true },
		{ u"md3_no_backing"_q, false },
		{ u"hide_news_badge"_q, false },
		{ u"md3_settings"_q, false },
		{ u"md3_dialogs"_q, false },
		{ u"material_design"_q, true },
		{ u"custom_chat_themes"_q, true },
		{ u"app_icon"_q, QString() },
		{ u"welcome_shown"_q, false },
		{ u"local_premium_emoji"_q, true },
		{ u"reply_full_quote"_q, false },
		{ u"poll_results_before_voting"_q, false },
		{ u"bottom_button"_q, 0 },
		{ u"wide_posts"_q, false },
		{ u"ai_chat_key"_q, QString() },
		{ u"ai_chat_model"_q, 0 },
		{ u"ai_chat_role"_q, 0 },
		{ u"ai_chat_history"_q, 3 },
		{ u"ai_chat_streaming"_q, true },
		{ u"ai_chat_temperature"_q, 10 },
		{ u"plugins_enabled"_q, true },
		{ u"plugins_pinned"_q, QString() },
		{ u"plugins_compact_view"_q, false },
		{ u"project_badges"_q, true },
		{ u"topbar_avatar"_q, true },
		{ u"player_md3"_q, true },
		{ u"player_mini_ring"_q, false },
		{ u"player_mini_lyrics_animation"_q, 0 },
		{ u"player_window_geometry"_q, QString() },
		{ u"player_mode"_q, 0 },
		{ u"player_rhythm"_q, true },
		{ u"player_rhythm_beat"_q, 100 },
		{ u"player_rhythm_speed"_q, 100 },
		{ u"player_rhythm_light"_q, 100 },
		{ u"player_live_gradient"_q, false },
		{ u"player_gpu"_q, true },
		{ u"player_font"_q, QString() },
		{ u"separate_volumes"_q, true },
		{ u"voice_volume"_q, 90 },
		{ u"player_change_pitch"_q, false },
		{ u"player_lyrics"_q, true },
		{ u"player_cover_color"_q, true },
		{ u"player_line_progress"_q, true },
		{ u"player_lyrics_soft_glow"_q, false },
		{ u"player_lyrics_glow_strength"_q, 100 },
		{ u"player_lyrics_left"_q, false },
		{ u"player_queue_right"_q, true },
		{ u"player_hide_controls"_q, false },
		{ u"player_lyrics_google_sans"_q, false },
		{ u"player_google_sans"_q, false },
		{ u"am_enabled"_q, true },
		{ u"am_on_open"_q, true },
		{ u"am_on_scroll"_q, true },
		{ u"am_native_send"_q, true },
		{ u"bubble_in_color"_q, QString() },
		{ u"bubble_out_color"_q, QString() },
		{ u"bubble_in_opacity"_q, 85 },
		{ u"bubble_out_opacity"_q, 85 },
		{ u"bubble_other_themes"_q, false },
		{ u"bubble_in_dim"_q, 25 },
		{ u"bubble_out_dim"_q, 25 },
		{ u"am_dates"_q, true },
		{ u"am_date_style"_q, 0 },
		{ u"am_date_size"_q, 1 },
		{ u"am_date_speed"_q, 1 },
		{ u"am_dark_safe"_q, true },
		{ u"am_reduce_motion"_q, false },
		{ u"am_profile"_q, 1 },
		{ u"am_follow_profile"_q, true },
		{ u"am_intensity"_q, 1 },
		{ u"am_style"_q, 4 },
		{ u"am_speed"_q, 1 },
		{ u"am_random_chat"_q, false },
		{ u"am_random_mode"_q, 1 },
		{ u"plugins_safe_mode"_q, false },
		{ u"plugins_message_events"_q, false },
	});
	return result;
}

void QueueAppearanceUpdate() {
	// Settings imports and sliders can change several keys in one event.
	// Let Qt coalesce them into the next paint instead of arming a 16 ms timer.
	static auto pending = false;
	if (pending || !qApp) {
		return;
	}
	pending = true;
	QMetaObject::invokeMethod(qApp, [] {
		pending = false;
		for (const auto widget : QApplication::allWidgets()) {
			// A parent's repaint already covers its translucent children.
			if (widget->isVisible() && (widget->isWindow()
					|| widget->testAttribute(Qt::WA_OpaquePaintEvent)
					|| widget->autoFillBackground()
					|| widget->testAttribute(Qt::WA_StyledBackground))) {
				widget->update();
			}
		}
	}, Qt::QueuedConnection);
}

} // namespace

Config &Config::Instance() {
	static const auto result = new Config();
	return *result;
}

Config::Config()
: _saveTimer([=] { saveNow(); }) {
}

void Config::setWorkingDir(const QString &path) {
	_path = path + u"tdata/extera.json"_q;
	_loaded = false;
	_dirty = false;
	_values = QJsonObject();
	load();
	qApp->setProperty("hgTypingDuration", intValue(u"ta_duration"_q));
	qApp->setProperty("hgTypingStyle", intValue(u"ta_character"_q));
	ApplyInterfaceIcons(intValue(u"interface_icon_pack"_q));
	_wallpaperParticles = Seasonal::Read(_values, false);
	_menuParticles = Seasonal::Read(_values, true);
	refreshAppearance();
	refreshChatTiles();
	refreshChatHighlight();
	_inlineHighlights = boolValue(u"inline_highlights"_q);
	++_inlineRevision;
	AyuUiSettings::setNoButtonBacking(boolValue(u"md3_no_backing"_q));
	AyuUiSettings::setMaterialMenus(boolValue(u"md3_menus"_q));
	AyuUiSettings::setMaterialDialogs(boolValue(u"md3_dialogs"_q));
	AyuUiSettings::setMaterialSettings(boolValue(u"md3_settings"_q));
	AyuUiSettings::setTypingAnimation(
		boolValue(u"typing_animation"_q) && !boolValue(u"weak_device_mode"_q));
}

void Config::refreshAppearance() {
	// Resolve strings and clamp imported values once, not for each bubble
	// on every scroll frame. Alpha is controlled by its own slider.
	const auto read = [&](bool out) {
		const auto hex = stringValue(out ? u"bubble_out_color"_q : u"bubble_in_color"_q);
		return BubbleAppearance{
			.color = (hex.size() == 7 && hex.startsWith(u'#')) ? QColor(hex) : QColor(),
			.opacity = std::clamp(intValue(out
				? u"bubble_out_opacity"_q : u"bubble_in_opacity"_q), 20, 100),
			.dim = std::clamp(intValue(out
				? u"bubble_out_dim"_q : u"bubble_in_dim"_q), 0, 100),
		};
	};
	_incoming = read(false);
	_outgoing = read(true);
	_bubbleOtherThemes = boolValue(u"bubble_other_themes"_q);
	_weakDevice = boolValue(u"weak_device_mode"_q);
	_wallpaperPath = stringValue(u"wallpaper_video"_q);
	_wallpaperFilter = intValue(u"wallpaper_filter"_q);
	_wallpaperIntensity = std::clamp(intValue(u"wallpaper_intensity"_q), 0, 100);
	_wallpaperEffect = Seasonal::Effect(intValue(u"wallpaper_effect"_q), false);
	_wallpaperDim = std::clamp(intValue(u"wallpaper_dim"_q), 0, 100);
	_wallpaperTint = std::clamp(intValue(u"wallpaper_tint"_q), 0, 40);
	AyuUiSettings::setMenuBacking(boolValue(u"md3_menu_backing"_q));
	AyuUiSettings::setMenuStagger(boolValue(u"md3_menu_stagger"_q)
		&& !_weakDevice
		&& !boolValue(u"am_reduce_motion"_q));
}

void Config::refreshChatTiles() {
	_chatTiles = {
		.gap = std::clamp(intValue(u"md3_tile_gap"_q), 0, 5),
		.radius = std::clamp(intValue(u"md3_tile_radius"_q), 0, 28),
		.inner = std::clamp(intValue(u"md3_tile_inner"_q), 0, 28),
		.background = boolValue(u"md3_tile_background"_q),
	};
}

void Config::refreshChatHighlight() {
	const auto hex = stringValue(u"chat_highlight_tint"_q);
	_chatHighlight = {
		.tint = (hex.size() == 7 && hex.startsWith(u'#')) ? QColor(hex) : QColor(),
		.brightness = std::clamp(intValue(u"chat_highlight_brightness"_q), -100, 100),
		.strength = std::clamp(intValue(u"chat_highlight_strength"_q), 0, 100),
	};
}

QString Config::path() const {
	return _path;
}

void Config::load() {
	if (_loaded) {
		return;
	}
	if (_path.isEmpty()) {
		return;
	}
	_loaded = true;
	auto file = QFile(path());
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto document = QJsonDocument::fromJson(file.readAll());
	if (document.isObject()) {
		_values = document.object();
		SettingsBackup::MigrateAppearance(_values);
		_dirty = (_values != document.object());
	}
}

QJsonValue Config::value(const QString &key) const {
	const_cast<Config*>(this)->load();
	const auto i = _values.constFind(key);
	if (i != _values.constEnd()) {
		return *i;
	}
	return Defaults().value(key);
}

void Config::set(const QString &key, QJsonValue value) {
	load();
	if (value == Defaults().value(key)) {
		if (!_values.contains(key)) {
			return;
		}
		_values.remove(key);
	} else if (_values.value(key) == value) {
		return;
	} else {
		_values.insert(key, value);
	}
	_dirty = true;
	_saveTimer.callOnce(kSaveDelay);
	if (key == u"interface_icon_pack"_q) {
		ApplyInterfaceIcons(intValue(key));
		QueueAppearanceUpdate();
	} else if (key == u"ta_duration"_q) {
		qApp->setProperty("hgTypingDuration", intValue(key));
	} else if (key == u"ta_character"_q) {
		qApp->setProperty("hgTypingStyle", intValue(key));
	} else if (key == u"md3_no_backing"_q) {
		AyuUiSettings::setNoButtonBacking(boolValue(key));
	} else if (key == u"md3_menus"_q) {
		AyuUiSettings::setMaterialMenus(boolValue(key));
	} else if (key == u"md3_dialogs"_q) {
		AyuUiSettings::setMaterialDialogs(boolValue(key));
	} else if (key == u"md3_settings"_q) {
		AyuUiSettings::setMaterialSettings(boolValue(key));
	} else if (key == u"typing_animation"_q || key == u"weak_device_mode"_q) {
		AyuUiSettings::setTypingAnimation(
			boolValue(u"typing_animation"_q) && !boolValue(u"weak_device_mode"_q));
	}
	if (key.startsWith(u"menu_effect_"_q)) {
		_menuParticles = Seasonal::Read(_values, true);
	} else if (Seasonal::ProfileKey(key)) {
		_wallpaperParticles = Seasonal::Read(_values, false);
	} else if (key == u"wallpaper_effect"_q) {
		_wallpaperEffect = Seasonal::Effect(intValue(key), false);
	} else if (key.startsWith(u"bubble_"_q)
			|| (key.startsWith(u"wallpaper_"_q)
				&& key != u"wallpaper_in_dialogs"_q
				&& key != u"wallpaper_over_messages"_q)
			|| key.startsWith(u"md3_menu_"_q) || key == u"weak_device_mode"_q
			|| key == u"am_reduce_motion"_q) {
		refreshAppearance();
		QueueAppearanceUpdate();
	} else if (key.startsWith(u"inline"_q)) {
		_inlineHighlights = boolValue(u"inline_highlights"_q);
		++_inlineRevision;
		QueueAppearanceUpdate();
	} else if (key.startsWith(u"chat_highlight_"_q)) {
		// Chat lists repaint their visible region from the change stream.
		// Don't invalidate the whole window and its chat background.
		refreshChatHighlight();
	} else if (key.startsWith(u"md3_tile_"_q)) {
		refreshChatTiles();
	} else if (key.startsWith(u"md3_"_q)) {
		QueueAppearanceUpdate();
	}
	_changes.fire_copy(key);
}

bool Config::boolValue(const QString &key) const {
	return value(key).toBool();
}

int Config::intValue(const QString &key) const {
	return value(key).toInt();
}

QString Config::stringValue(const QString &key) const {
	return value(key).toString();
}

void Config::setBool(const QString &key, bool value) {
	set(key, value);
}

void Config::setInt(const QString &key, int value) {
	set(key, value);
}

void Config::setString(const QString &key, const QString &value) {
	set(key, value);
}

rpl::producer<bool> Config::boolChanges(const QString &key) const {
	return rpl::single(
		boolValue(key)
	) | rpl::then(_changes.events(
	) | rpl::filter(
		rpl::mappers::_1 == key
	) | rpl::map([=] {
		return boolValue(key);
	})) | rpl::distinct_until_changed();
}

rpl::producer<QString> Config::stringChanges(const QString &key) const {
	return rpl::single(
		stringValue(key)
	) | rpl::then(_changes.events(
	) | rpl::filter(
		rpl::mappers::_1 == key
	) | rpl::map([=] {
		return stringValue(key);
	})) | rpl::distinct_until_changed();
}

rpl::producer<int> Config::intChanges(const QString &key) const {
	return rpl::single(
		intValue(key)
	) | rpl::then(_changes.events(
	) | rpl::filter(
		rpl::mappers::_1 == key
	) | rpl::map([=] {
		return intValue(key);
	})) | rpl::distinct_until_changed();
}

rpl::producer<QString> Config::changes() const {
	return _changes.events();
}

QByteArray Config::exportJson() const {
	const_cast<Config*>(this)->load();
	return SettingsBackup::Export(Defaults(), _values);
}

bool Config::importJson(const QByteArray &data) {
	// Validate the whole file before emitting any live settings changes.
	const auto imported = SettingsBackup::Read(Defaults(), data);
	if (imported.isEmpty()) {
		return false;
	}
	for (auto i = imported.constBegin(); i != imported.constEnd(); ++i) {
		set(i.key(), i.value());
	}
	return true;
}

void Config::resetKey(const QString &key) {
	if (Defaults().contains(key)) {
		set(key, Defaults().value(key));
	}
}

void Config::reset() {
	load();
	const auto keys = _values.keys();
	for (const auto &key : keys) {
		if (key != u"plugins_safe_mode"_q && key != u"plugins_enabled"_q) {
			set(key, Defaults().value(key));
		}
	}
}

void Config::saveNow() {
	_saveTimer.cancel();
	// A second, idle client must not overwrite edits made in another instance.
	if (!_dirty || _path.isEmpty()) {
		return;
	}
	auto saved = _values;
	if (saved.value(u"md3_menus"_q).toBool() && saved.value(u"md3_no_backing"_q).toBool()) {
		// An explicit default distinguishes this profile from a legacy one.
		saved.insert(u"md3_menu_backing"_q, boolValue(u"md3_menu_backing"_q));
	}
	if (SettingsBackup::Write(path(), QJsonDocument(saved).toJson(QJsonDocument::Indented))) {
		_dirty = false;
	}
}

namespace {

// Features both clients have: HeartGram keeps one setting, AyuGram's, and the
// exteraGram code reads it under the old key. Settings rows for these keys are
// not shown in the exteraGram pages (see settings_extera.cpp).
using AyuBoolGetter = bool(*)(const AyuSettings &);
using AyuIntGetter = int(*)(const AyuSettings &);

[[nodiscard]] const QHash<QString, AyuBoolGetter> &AyuBools() {
	static const auto result = QHash<QString, AyuBoolGetter>{
		{ u"remove_message_tail"_q, [](const AyuSettings &a) { return a.removeMessageTail(); } },
		{ u"disable_notification_delay"_q, [](const AyuSettings &a) { return a.disableNotificationsDelay(); } },
		{ u"local_premium_emoji"_q, [](const AyuSettings &a) { return a.localPremium(); } },
		{ u"hide_all_chats"_q, [](const AyuSettings &a) { return a.hideAllChatsFolder(); } },
		{ u"hide_stories"_q, [](const AyuSettings &a) { return a.disableStories(); } },
		{ u"hide_share_button"_q, [](const AyuSettings &a) { return a.hideFastShare(); } },
		{ u"md3_switches"_q, [](const AyuSettings &a) { return a.materialSwitches(); } },
		{ u"filter_zalgo"_q, [](const AyuSettings &a) { return a.filterZalgo(); } },
		{ u"disable_greeting_sticker"_q, [](const AyuSettings &a) { return a.disableGreetingSticker(); } },
		{ u"unlimited_recent_stickers"_q, [](const AyuSettings &a) { return a.unlimitedRecentStickers(); } },
		{ u"disable_telegram_ai"_q, [](const AyuSettings &a) { return !a.showAiEditorButtonInMessageField(); } },
		{ u"custom_chat_themes"_q, [](const AyuSettings &a) { return !a.disableCustomBackgrounds(); } },
		{ u"time_with_seconds"_q, [](const AyuSettings &a) { return a.showMessageSeconds(); } },
		{ u"edited_icon"_q, [](const AyuSettings &a) { return a.replaceBottomInfoWithIcons(); } },
		{ u"hide_reactions_channels"_q, [](const AyuSettings &a) { return !a.showChannelReactions(); } },
		{ u"hide_reactions_groups"_q, [](const AyuSettings &a) { return !a.showGroupReactions(); } },
		{ u"hide_reactions_private"_q, [](const AyuSettings &a) { return !a.showPrivateChatReactions(); } },
		{ u"hide_phone"_q, [](const AyuSettings &) { return false; } },
	};
	return result;
}

[[nodiscard]] const QHash<QString, AyuIntGetter> &AyuInts() {
	static const auto result = QHash<QString, AyuIntGetter>{
		{ u"show_id_dc"_q, [](const AyuSettings &a) { return int(a.showPeerId()); } },
		// AyuGram implements these itself; the exteraGram variants stay off.
		{ u"bottom_button"_q, [](const AyuSettings &) { return 0; } },
		{ u"translate_provider"_q, [](const AyuSettings &) { return 0; } },
	};
	return result;
}

[[nodiscard]] std::optional<bool> AyuBool(const QString &key) {
	const auto &all = AyuBools();
	const auto i = all.constFind(key);
	if (i == all.constEnd()) {
		return std::nullopt;
	}
	return (*i)(AyuSettings::getInstance());
}

[[nodiscard]] std::optional<int> AyuInt(const QString &key) {
	const auto &all = AyuInts();
	const auto i = all.constFind(key);
	if (i == all.constEnd()) {
		return std::nullopt;
	}
	return (*i)(AyuSettings::getInstance());
}

} // namespace

bool Bool(const QString &key) {
	if (const auto value = AyuBool(key)) {
		return *value;
	}
	return Config::Instance().boolValue(key);
}

int Int(const QString &key) {
	if (const auto value = AyuInt(key)) {
		return *value;
	}
	return Config::Instance().intValue(key);
}

QString String(const QString &key) {
	if (key == u"app_icon"_q) {
		return QString(); // The app icon is AyuGram's setting.
	}
	return Config::Instance().stringValue(key);
}

int RecentStickersLimit(int serverLimit) {
	return Bool(u"unlimited_recent_stickers"_q)
		? std::max(serverLimit, 200)
		: serverLimit;
}

} // namespace Extera
