#pragma once

#include <QtCore/QHash>
#include <QtCore/QStringList>
#include <QtCore/QUrl>

namespace Core::DeepLinks::HeartGramSettings {
using namespace Qt::StringLiterals;

[[nodiscard]] inline const QHash<QString, QString> &Md3Rows() {
	static const auto rows = QHash<QString, QString>{
		{ u"md3All"_s, u"extera/material_design"_s },
		{ u"md3_menus"_s, u"extera/option/md3_menus"_s },
		{ u"md3_menu_backing"_s, u"extera/option/md3_menu_backing"_s },
		{ u"md3_menu_stagger"_s, u"extera/option/md3_menu_stagger"_s },
		{ u"md3_menu_no_backing"_s, u"extera/option/md3_no_backing"_s },
		{ u"md3Slider"_s, u"extera/option/md3_sliders"_s },
		{ u"md3Switch"_s, u"ayu/materialSwitches"_s },
		{ u"md3SettingsSections"_s, u"extera/option/md3_settings"_s },
		{ u"md3Player"_s, u"extera/option/player_md3"_s },
		{ u"tiles"_s, u"extera/option/md3_chat_list"_s },
		{ u"tiles_radius"_s, u"extera/md3_tile_radius"_s },
		{ u"tiles_gap"_s, u"extera/md3_tile_gap"_s },
	};
	return rows;
}

[[nodiscard]] inline bool IsControl(const QString &id) {
	return id.startsWith(u"ayu/"_s)
		|| id.startsWith(u"extera/"_s)
		|| id.startsWith(u"heartgram/"_s);
}

[[nodiscard]] inline QString PublicRow(const QString &id) {
	// Both upstream credit pages have a "channel" button.
	if (id == u"ayu/channel"_s) {
		return u"base_channel"_s;
	}
	if (id.startsWith(u"extera/option/"_s)) {
		return id.sliced(u"extera/option/"_s.size());
	}
	if (id.startsWith(u"extera/"_s) || id.startsWith(u"ayu/"_s)) {
		return id.sliced(id.indexOf(u'/') + 1);
	}
	return id;
}

[[nodiscard]] inline QString Link(const QString &id) {
	const auto md3 = Md3Rows().key(id);
	if (!md3.isEmpty()) {
		return u"https://t.me/HeartGramSettings/md3?r="_s + md3;
	}
	const auto row = PublicRow(id);
	if (row == u"inline_math"_s) {
		return u"https://t.me/HeartGramSettings/inlineResults?r=inlineCalculator"_s;
	}
	if (row.startsWith(u"inline"_s)) {
		return u"https://t.me/HeartGramSettings/inlineResults?r="_s
			+ QString::fromLatin1(QUrl::toPercentEncoding(row));
	}
	return u"https://t.me/HeartGramSettings/settings?r="_s
		+ QString::fromLatin1(QUrl::toPercentEncoding(row));
}

[[nodiscard]] inline QStringList Ids(const QString &row) {
	if (row.isEmpty()) {
		return {};
	}
	if (row.startsWith(u"ayu/"_s) || row.startsWith(u"extera/"_s)) {
		return { row };
	}
	auto result = QStringList();
	const auto branded = row.startsWith(u"heartgram/"_s);
	if (branded) {
		result.push_back(row);
	}
	const auto key = branded ? row.sliced(u"heartgram/"_s.size()) : row;
	if (const auto md3 = Md3Rows().value(key); !md3.isEmpty()) {
		result.push_back(md3);
	} else if (key == u"inlineCalculator"_s) {
		result.push_back(u"extera/inline_math"_s);
	} else if (key == u"monetSeed"_s) {
		result.push_back(u"extera/monet_seed"_s);
	} else if (key == u"base_channel"_s) {
		result.push_back(u"ayu/channel"_s);
	} else if (key == u"channel"_s) {
		result.push_back(u"extera/channel"_s);
	} else if (!key.isEmpty()) {
		result.push_back(u"extera/"_s + key);
		result.push_back(u"extera/option/"_s + key);
		result.push_back(u"ayu/"_s + key);
		if (!branded) {
			result.push_back(row);
		}
	}
	return result;
}

} // namespace Core::DeepLinks::HeartGramSettings
