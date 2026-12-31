#pragma once

#include <algorithm>
#include <array>
#include <QtCore/QJsonObject>

namespace Extera::Seasonal {
using namespace Qt::StringLiterals;

// Stored indices differ between the wallpaper and the drawer. Append new
// effects without renumbering holiday, firefly or automatic preferences.
inline constexpr auto kHoliday = 4;
inline constexpr auto kAuto = 5;
inline constexpr auto kRain = 6;
inline constexpr auto kKinds = std::array{ 1, 2, 3, 4, kRain };

[[nodiscard]] constexpr int Effect(int choice, bool menu, bool holiday = false) {
	if (menu && choice == kHoliday) {
		return holiday ? 1 : 0;
	}
	if (menu && choice > kHoliday) {
		--choice;
	}
	return (choice >= 0 && choice <= kRain) ? choice : 0;
}

[[nodiscard]] constexpr int Season(int month) {
	return (month == 12 || month <= 2) ? 1
		: (month <= 5) ? 2
		: (month <= 8) ? 4
		: 3;
}

struct Profile {
	int density = 100;
	int speed = 100;
	int angle = 0;
	int spread = 80;
	int listDensity = 0; // Zero follows the wallpaper.

	[[nodiscard]] int amount(bool list) const {
		return (list && listDensity) ? listDensity : density;
	}
	bool operator==(const Profile &) const = default;
};

using Profiles = std::array<Profile, kRain + 1>;

[[nodiscard]] inline Profile Default(int kind) {
	return { .angle = (kind == kRain) ? 10 : 0 };
}

[[nodiscard]] inline QString Prefix(bool menu) {
	return menu ? u"menu_effect_"_s : u"wallpaper_"_s;
}

[[nodiscard]] inline QString Prefix(bool menu, int kind) {
	static const auto names = std::array{
		QString(), u"snow_"_s, u"sakura_"_s, u"leaves_"_s,
		u"fireflies_"_s, QString(), u"rain_"_s,
	};
	return Prefix(menu) + names[kind];
}

[[nodiscard]] inline bool ProfileKey(const QString &key) {
	return key.startsWith(u"wallpaper_"_s) && (key.endsWith(u"_density"_s)
		|| key.endsWith(u"_speed"_s) || key.endsWith(u"_angle"_s)
		|| key.endsWith(u"_spread"_s));
}

// The former zone-wide controls applied to all four original effects.
// A new rain profile always starts with the mobile defaults.
inline void Migrate(QJsonObject &values) {
	for (const auto menu : { false, true }) {
		for (const auto &field : { u"density"_s, u"speed"_s, u"dialogs_density"_s }) {
			if (menu && field == u"dialogs_density"_s) {
				continue;
			}
			const auto old = values.take(Prefix(menu) + field);
			if (old.isUndefined()) {
				continue;
			}
			for (const auto kind : kKinds) {
				const auto key = Prefix(menu, kind) + field;
				if (kind != kRain && !values.contains(key)) {
					values.insert(key, old);
				}
			}
		}
	}
}

template <typename Callback>
void Visit(bool menu, int kind, const Profile &p, Callback callback) {
	const auto key = Prefix(menu, kind);
	callback(key + u"density"_s, p.density);
	callback(key + u"speed"_s, p.speed);
	callback(key + u"angle"_s, p.angle);
	if (!menu) {
		callback(key + u"dialogs_density"_s, p.listDensity);
	}
	if (kind == kRain) {
		callback(key + u"spread"_s, p.spread);
	}
}

[[nodiscard]] inline QJsonObject WithDefaults(QJsonObject values) {
	for (const auto menu : { false, true }) {
		for (const auto kind : kKinds) {
			Visit(menu, kind, Default(kind), [&](const QString &key, int value) {
				values.insert(key, value);
			});
		}
	}
	return values;
}

[[nodiscard]] inline Profiles Read(const QJsonObject &values, bool menu) {
	auto result = Profiles();
	for (const auto kind : kKinds) {
		const auto key = Prefix(menu, kind);
		auto &p = result[kind];
		p = Default(kind);
		const auto read = [&](const QString &field, int fallback) {
			return values.value(key + field).toInt(fallback);
		};
		p.density = std::clamp(read(u"density"_s, p.density), 25, 200);
		p.speed = std::clamp(read(u"speed"_s, p.speed), 25, 200);
		p.angle = std::clamp(read(u"angle"_s, p.angle), -60, 60);
		if (!menu) {
			const auto list = read(u"dialogs_density"_s, 0);
			p.listDensity = list > 0 ? std::clamp(list, 25, 200) : 0;
		}
		if (kind == kRain) {
			p.spread = std::clamp(read(u"spread"_s, p.spread), 0, 100);
		}
	}
	return result;
}

} // namespace Extera::Seasonal
