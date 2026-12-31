// Standalone Qt Core test: c++ -std=c++20 settings_backup_tests.cpp $(pkg-config --cflags --libs Qt6Core)
#include "../Telegram/SourceFiles/ayu/data/entities.h"
#include "../Telegram/SourceFiles/extera/extera_settings_backup.h"

#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtCore/QUuid>

#include <cassert>
#include <cstdio>

int main() {
	using namespace Extera::SettingsBackup;
	using namespace Qt::StringLiterals;
	// A filter UUID contains arbitrary bytes, including embedded zeroes.
	const auto uuid = QUuid::fromString(u"ff008080-0000-4000-8000-000000000001"_s);
	const auto bytes = uuid.toRfc4122();
	auto filter = RegexFilter{};
	filter.id.assign(bytes.begin(), bytes.end());
	filter.text = "проверка";
	const auto global = filter.toJson();
	assert(global.value("id").toString() == uuid.toString(QUuid::WithoutBraces));
	assert(global.value("dialogId").isNull());
	filter.dialogId = -1001234567890LL;
	const auto local = QJsonDocument::fromJson(QJsonDocument(filter.toJson()).toJson()).object();
	assert(local.value("dialogId").toInteger() == *filter.dialogId);
	assert(local.value("text").toString() == u"проверка"_s);

	const auto defaults = Extera::Seasonal::WithDefaults(QJsonObject{
		{ u"wallpaper_video"_s, QString() },
		{ u"wallpaper_filter"_s, 0 },
		{ u"wallpaper_intensity"_s, 100 },
		{ u"wallpaper_effect"_s, 0 },
		{ u"interface_icon_pack"_s, 0 },
		{ u"menu_effect"_s, 4 },
		{ u"md3_menus"_s, false },
		{ u"md3_no_backing"_s, false },
		{ u"md3_menu_backing"_s, true },
		{ u"am_enabled"_s, false },
		{ u"ta_duration"_s, 260 },
		{ u"bubble_in_dim"_s, 0 },
		{ u"bubble_out_dim"_s, 0 },
		{ u"player_rhythm"_s, true },
		{ u"player_window_geometry"_s, QString() },
		{ u"player_mini_lyrics_animation"_s, 0 },
		{ u"player_font"_s, QString() },
		{ u"plugins_safe_mode"_s, false },
		{ u"plugins_message_events"_s, false },
		{ u"plugins_enabled"_s, true },
		{ u"streamer_mask"_s, false },
		{ u"streamer_name"_s, true },
		{ u"streamer_hidden"_s, QString() },
		{ u"ai_chat_key"_s, QString() },
		{ u"wsproxy_secret"_s, QString() },
		{ u"feed_hidden"_s, QString() },
	});
	auto source = QJsonObject{
		{ u"wallpaper_video"_s, u"local.mp4"_s },
		{ u"wallpaper_filter"_s, 12 },
		{ u"wallpaper_effect"_s, 2 },
		{ u"wallpaper_density"_s, 175 },
		{ u"wallpaper_dialogs_density"_s, 25 },
		{ u"menu_effect"_s, 3 },
		{ u"menu_effect_density"_s, 75 },
		{ u"player_font"_s, u"Test font"_s },
		{ u"player_window_geometry"_s, u"local"_s },
		{ u"player_mini_lyrics_animation"_s, 2 },
		{ u"plugins_safe_mode"_s, true },
		{ u"plugins_message_events"_s, true },
		{ u"plugins_enabled"_s, false },
		{ u"streamer_mask"_s, true },
		{ u"streamer_name"_s, false },
		{ u"streamer_hidden"_s, u"123"_s },
		{ u"ai_chat_key"_s, u"local"_s },
		{ u"wsproxy_secret"_s, u"local"_s },
		{ u"feed_hidden"_s, u"123"_s },
		{ u"private_extension"_s, u"local"_s },
	};
	MigrateAppearance(source);
	const auto data = Export(defaults, source);
	assert(!data.contains("local") && !data.contains("plugins_safe_mode"));
	assert(!data.contains("plugins_message_events"));
	assert(Read(defaults, R"({"plugins_message_events":true})").isEmpty());
	assert(!data.contains("plugins_enabled") && !data.contains("streamer_"));
	assert(Read(defaults, R"({"plugins_enabled":true,"plugins_safe_mode":false})").isEmpty());
	assert(Read(defaults, R"({"streamer_mask":false,"streamer_name":false})").isEmpty());
	const auto mixed = Read(defaults, R"({"streamer_mask":false,"wallpaper_filter":2})");
	assert(mixed.size() == 1 && mixed.value(u"wallpaper_filter"_s).toInt() == 2);
	assert(!data.contains("feed_hidden") && !data.contains("private_extension"));
	const auto result = Read(defaults, data);
	assert(result.size() == 15 + 21 + 16); // Base + wallpaper + menu.
	assert(result.value(u"interface_icon_pack"_s).toInt(-1) == 0);
	assert(Read(defaults, R"({"wallpaper_video":"local.mp4"})").isEmpty());
	assert(result.value(u"wallpaper_filter"_s).toInt() == 12);
	assert(result.value(u"wallpaper_intensity"_s).toInt() == 100);
	assert(result.value(u"player_mini_lyrics_animation"_s).toInt() == 2);
	assert(!result.contains(u"player_window_geometry"_s));
	assert(Read(defaults, R"({"player_window_geometry":"other"})").isEmpty());
	assert(result.value(u"wallpaper_effect"_s).toInt() == 2);
	namespace Weather = Extera::Seasonal;
	const auto wall = Weather::Read(result, false);
	const auto menu = Weather::Read(result, true);
	assert(result.value(u"menu_effect"_s).toInt() == 3);
	for (const auto kind : { 1, 2, 3, 4 }) {
		assert(wall[kind].amount(false) == 175 && wall[kind].amount(true) == 25);
		assert(menu[kind].density == 75 && menu[kind].speed == 100);
	}
	assert(wall[Weather::kRain] == Weather::Default(Weather::kRain));
	assert(menu[Weather::kRain] == Weather::Default(Weather::kRain));
	const auto old = Read(defaults,
		R"({"wallpaper_speed":127,"wallpaper_snow_speed":50,"menu_effect_speed":34})");
	assert(old.value(u"wallpaper_snow_speed"_s).toInt() == 50);
	assert(old.value(u"wallpaper_fireflies_speed"_s).toInt() == 127);
	assert(old.value(u"menu_effect_sakura_speed"_s).toInt() == 34);
	assert(!old.contains(u"menu_effect_rain_speed"_s) && !old.contains(u"wallpaper_speed"_s));
	const auto custom = Read(defaults,
		R"({"wallpaper_effect":6,"menu_effect":7,"menu_effect_rain_spread":4,)"
		R"("wallpaper_rain_angle":-20,"wallpaper_rain_dialogs_density":30})");
	const auto restored = Read(defaults, Export(defaults, custom));
	assert(Weather::Read(restored, true)[Weather::kRain].spread == 4);
	assert(Weather::Read(restored, false)[Weather::kRain].spread == 80);
	assert(Weather::Read(restored, false)[Weather::kRain].amount(true) == 30);
	assert(Weather::Read(restored, false)[Weather::kRain].angle == -20);
	assert(Read(defaults, R"({"wallpaper_density":"100"})").isEmpty());
	assert(Read(defaults, R"({"menu_effect_rain_spread":true})").isEmpty());
	assert(Read(defaults, R"({"wallpaper_snow":true})").value(u"wallpaper_effect"_s).toInt() == 1);
	assert(Read(defaults, R"({"wallpaper_effect":3,"wallpaper_snow":false})")
		.value(u"wallpaper_effect"_s).toInt() == 3);
	assert(result.value(u"player_font"_s).toString() == u"Test font");
	assert(result.value(u"am_enabled"_s) == QJsonValue(false));
	assert(result.value(u"player_rhythm"_s) == QJsonValue(true));
	assert(result.value(u"ta_duration"_s).toInt() == 260);
	for (const auto invalid : {
			"", "{", "[]", "{}", R"({"alien":42})", R"({"plugins_safe_mode":false})",
			R"({"ai_chat_key":"local","wsproxy_secret":"local","feed_hidden":"123"})",
			R"({"wallpaper_snow":true,"ta_duration":3.5})",
			R"({"wallpaper_snow":"false"})", R"({"am_enabled":1})",
			R"({"ta_duration":4294967296})", R"({"player_font":[]})" }) {
		assert(Read(defaults, invalid).isEmpty());
	}
	const auto partial = Read(defaults,
		R"({"wallpaper_snow":false,"unknown":true,"plugins_safe_mode":false})");
	assert(partial.size() == 1 && partial.value(u"wallpaper_effect"_s) == QJsonValue(0));
	const auto legacy = Read(defaults,
		R"({"bubble_dim":25,"bubble_out_dim":10,"md3_menus":true,"md3_no_backing":true})");
	assert(legacy.value(u"bubble_in_dim"_s).toInt() == 25);
	assert(legacy.value(u"bubble_out_dim"_s).toInt() == 10);
	assert(legacy.value(u"md3_menu_backing"_s) == QJsonValue(false));
	auto dir = QTemporaryDir();
	assert(dir.isValid());
	const auto path = dir.filePath(u"settings.json"_s);
	assert(!Write(dir.path(), data));
	assert(Write(path, "{}"));
	assert(Write(path, data));
	auto file = QFile(path);
	assert(file.open(QIODevice::ReadOnly));
	assert(file.readAll() == data);
	std::puts("Settings backup, validation, migration and save checks passed.");
}
