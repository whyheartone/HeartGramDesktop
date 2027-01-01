#pragma once

#include "extera_seasonal.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>

namespace Extera::SettingsBackup {
using namespace Qt::StringLiterals;

inline void MigrateAppearance(QJsonObject &values) {
	Seasonal::Migrate(values);
	values.remove(u"player_background_fps"_s);
	if (values.value(u"wallpaper_snow"_s).isBool()) {
		const auto enabled = values.take(u"wallpaper_snow"_s).toBool();
		if (!values.contains(u"wallpaper_effect"_s)) {
			values.insert(u"wallpaper_effect"_s, enabled ? 1 : 0);
		}
	}
	if (values.contains(u"bubble_dim"_s)) {
		const auto dim = values.take(u"bubble_dim"_s);
		for (const auto &key : { u"bubble_in_dim"_s, u"bubble_out_dim"_s }) {
			if (!values.contains(key)) {
				values.insert(key, dim);
			}
		}
	}
	// The old button setting also removed the menu shell. Keep existing
	// bare menus bare once, then let the two switches work independently.
	if (!values.contains(u"md3_menu_backing"_s)
			&& values.value(u"md3_menus"_s).toBool()
			&& values.value(u"md3_no_backing"_s).toBool()) {
		values.insert(u"md3_menu_backing"_s, false);
	}
}

// Keep credentials, plugin activation and privacy choices on this device.
[[nodiscard]] inline bool LocalOnly(const QString &key) {
	return key == u"plugins_enabled"_s
		|| key == u"plugins_safe_mode"_s
		|| key == u"plugins_message_events"_s
		|| key == u"player_window_geometry"_s
		|| key == u"wallpaper_video"_s
		|| key == u"video_subtitle_files"_s
		|| key == u"video_captions"_s
		|| key == u"ai_chat_key"_s
		|| key == u"wsproxy_secret"_s
		|| key == u"wsproxy_registered_port"_s
		|| key.startsWith(u"streamer_"_s)
		|| key == u"feed_hidden"_s
		|| key == u"welcome_shown"_s;
}

// Include default values for visual settings too. A saved "off" must
// override a customized target, even though the local file is sparse.
[[nodiscard]] inline bool IncludeDefault(const QString &key) {
	return key.startsWith(u"monet_"_s)
		|| key.startsWith(u"bubble_"_s)
		|| key.startsWith(u"wallpaper_"_s)
		|| key.startsWith(u"menu_effect"_s)
		|| key.startsWith(u"md3_"_s)
		|| key.startsWith(u"chat_highlight_"_s)
		|| key.startsWith(u"inline"_s)
		|| key.startsWith(u"player_"_s)
		|| key.startsWith(u"am_"_s)
		|| key.startsWith(u"glow_"_s)
		|| key.startsWith(u"ta_"_s)
		|| key == u"interface_icon_pack"_s
		|| key == u"media_glow"_s
		|| key == u"typing_animation"_s;
}

[[nodiscard]] inline bool Matches(const QJsonValue &value, const QJsonValue &def) {
	if (value.type() != def.type()) {
		return false;
	}
	// The numeric preferences are integers, including durations and indices.
	return !value.isDouble() || value.toDouble() == double(value.toInt());
}

[[nodiscard]] inline QByteArray Export(
		const QJsonObject &defaults,
		const QJsonObject &overrides) {
	auto result = QJsonObject();
	for (auto i = defaults.constBegin(); i != defaults.constEnd(); ++i) {
		const auto key = i.key();
		if (LocalOnly(key)) {
			continue;
		}
		const auto value = overrides.value(key);
		if (Matches(value, i.value())) {
			result.insert(key, value);
		} else if (IncludeDefault(key)) {
			result.insert(key, i.value());
		}
	}
	return QJsonDocument(result).toJson(QJsonDocument::Indented);
}

[[nodiscard]] inline QJsonObject Read(
		const QJsonObject &defaults,
		const QByteArray &data) {
	auto values = QJsonDocument::fromJson(data).object();
	MigrateAppearance(values);
	auto result = QJsonObject();
	for (auto i = values.constBegin(); i != values.constEnd(); ++i) {
		const auto key = i.key();
		if (key == u"wallpaper_snow"_s) { // Malformed legacy value.
			return {};
		}
		if (LocalOnly(key) || !defaults.contains(key)) {
			continue;
		}
		if (!Matches(i.value(), defaults.value(key))) {
			return {};
		}
		result.insert(key, i.value());
	}
	return result;
}

[[nodiscard]] inline bool Write(const QString &path, const QByteArray &data) {
	auto file = QSaveFile(path);
	return file.open(QIODevice::WriteOnly)
		&& file.write(data) == data.size()
		&& file.commit();
}

} // namespace Extera::SettingsBackup
