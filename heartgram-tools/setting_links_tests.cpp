// c++ -std=c++20 setting_links_tests.cpp $(pkg-config --cflags --libs Qt6Core)
#include "../Telegram/SourceFiles/core/deep_links/heartgram_settings_links.h"

#include <QtCore/QUrlQuery>

#include <cassert>
#include <cstdio>

namespace {

using namespace Core::DeepLinks::HeartGramSettings;
using namespace Qt::StringLiterals;

[[nodiscard]] QStringList Resolve(const QString &url) {
	const auto parsed = QUrl(url);
	assert(parsed.isValid());
	assert(parsed.host() == u"t.me"_s);
	const auto query = QUrlQuery(parsed);
	assert(query.queryItems().size() == 1);
	return Ids(query.queryItemValue(u"r"_s, QUrl::FullyDecoded));
}

void TestRows() {
	const auto prefix = u"https://t.me/HeartGramSettings/settings?r="_s;
	for (const auto key : {
			u"wallpaper_snow", u"typing_animation", u"message_menu",
			u"sticker_size", u"folder_title_style", u"translate_chats" }) {
		const auto id = u"extera/"_s + QString::fromUtf16(key);
		assert(Resolve(Link(id)).contains(id));
		assert(Resolve(prefix + u"heartgram%2F"_s + QString::fromUtf16(key)).contains(id));
	}
	const auto mode = u"extera/monet_mode"_s;
	const auto seed = u"extera/monet_seed"_s;
	assert(Link(mode) == prefix + u"monet_mode"_s);
	assert(Link(seed) == prefix + u"monet_seed"_s);
	assert(Resolve(Link(mode)).front() == mode);
	assert(Resolve(Link(seed)).front() == seed);
	assert(Resolve(prefix + u"extera%2Fmonet_mode"_s).front() == mode);
	assert(Resolve(prefix + u"heartgram%2Fmonet_mode"_s).contains(mode));
	assert(Resolve(u"https://t.me/HeartGramSettings/chatstyle?r=monetSeed"_s).front() == seed);
	assert(Resolve(u"https://t.me/HeartGramSettings/appearance?r=monetSeed"_s).front() == seed);
	assert(!Ids(u"monetStyle"_s).contains(mode));
	const auto own = u"heartgram/update_auto"_s;
	assert(Resolve(Link(own)).front() == own);
	const auto option = u"extera/option/sample"_s;
	assert(Link(option) == prefix + u"sample"_s);
	assert(Resolve(Link(option)).contains(option));
	const auto custom = u"ayu/test/цвет & + % #"_s;
	assert(Resolve(Link(custom)).contains(custom));
	assert(!Resolve(prefix + u"extera%252Fmonet_mode"_s).contains(mode));
	const auto highlights = u"extera/inline_highlights"_s;
	const auto inlinePrefix = u"https://t.me/HeartGramSettings/inlineResults?r="_s;
	assert(Link(highlights) == inlinePrefix + u"inline_highlights"_s);
	assert(Resolve(Link(highlights)).front() == highlights);
	assert(Resolve(prefix + u"inline_math"_s).front() == u"extera/inline_math"_s);
	assert(Resolve(Link(u"extera/inline_math"_s)).front() == u"extera/inline_math"_s);
	assert(Link(u"extera/inline_math"_s) == inlinePrefix + u"inlineCalculator"_s);
	for (const auto key : {
			u"inlineCurrencyRates", u"inlineMathResult", u"inlineUnitConversion",
			u"inlineTimeZones", u"inlineTargetCurrency", u"inlineMeasureSystem",
			u"inlineRubTarget", u"inlineNumberFormat", u"inlineDigitGrouping" }) {
		const auto id = u"extera/"_s + QString::fromUtf16(key);
		assert(Link(id) == inlinePrefix + QString::fromUtf16(key));
		assert(Resolve(Link(id)).front() == id);
	}
	assert(Ids(QString()).isEmpty());
	assert(!IsControl(u"notifications/badge"_s));
}

void TestChannels() {
	const auto prefix = u"https://t.me/HeartGramSettings/settings?r="_s;
	const auto channel = u"extera/channel"_s;
	const auto base = u"ayu/channel"_s;
	assert(Link(channel) == prefix + u"channel"_s);
	assert(Link(base) == prefix + u"base_channel"_s);
	assert(Resolve(Link(channel)) == QStringList{ channel });
	assert(Resolve(Link(base)) == QStringList{ base });
	assert(Resolve(prefix + u"extera%2Fchannel"_s) == QStringList{ channel });
	assert(Resolve(prefix + u"ayu%2Fchannel"_s) == QStringList{ base });
}

void TestMd3() {
	const auto prefix = u"https://t.me/HeartGramSettings/md3?r="_s;
	assert(Link(u"ayu/materialSwitches"_s) == prefix + u"md3Switch"_s);
	assert(Link(u"extera/option/md3_menus"_s) == prefix + u"md3_menus"_s);
	for (auto i = Md3Rows().cbegin(); i != Md3Rows().cend(); ++i) {
		assert(IsControl(i.value()));
		assert(Link(i.value()) == prefix + i.key());
		assert(Resolve(Link(i.value())).front() == i.value());
		assert(Ids(i.value()).front() == i.value());
	}
}

} // namespace

int main() {
	TestRows();
	TestChannels();
	TestMd3();
	std::puts("HeartGram settings links: OK");
}
