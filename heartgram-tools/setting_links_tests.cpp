// c++ -std=c++20 setting_links_tests.cpp $(pkg-config --cflags --libs Qt6Core)
#include "../Telegram/SourceFiles/core/deep_links/heartgram_settings_links.h"
#include "../Telegram/SourceFiles/core/deep_links/heartgram_clean_links.h"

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

void TestCleanLinks() {
	using Core::DeepLinks::CleanTrackingQuery;
	const auto page = u"https://example.org/a%20b"_s;
	const auto noisy = page + u"?UTM_source=test&item=1&fbclid=x&item=2&v=a+b%26%2F#p?x=3"_s;
	const auto clean = page + u"?item=1&item=2&v=a+b%26%2F#p?x=3"_s;
	assert(CleanTrackingQuery(noisy, true) == clean);
	assert(CleanTrackingQuery(noisy, false) == noisy);
	assert(CleanTrackingQuery(clean, true) == clean);
	assert(CleanTrackingQuery(page + u"?utm_medium=x#p"_s, true) == page + u"#p"_s);
	assert(CleanTrackingQuery(page + u"?gclid=x"_s, true) == page);
	assert(CleanTrackingQuery(page + u"?utm_zone=32&yclid=y"_s, true) == page + u"?utm_zone=32"_s);
	for (const auto &url : {
			u"tg://resolve?domain=user&utm_source=x"_s,
			u"https://t.me/HeartGramSettings/settings?r=monet_mode&utm_source=x"_s,
			u"https://foo.telegram.me./x?utm_source=x"_s,
			u"https://telegram.dog/x?utm_source=x"_s,
			page + u"#fragment?utm_source=x"_s,
			page + u"?utm_source=x;id=5"_s,
			page + u"?utm_source=x&code=123"_s,
			page + u"?token=hello&utm_term=y"_s,
			page + u"?a=%25&gclid=y&X-Amz-Signature=x"_s,
			page + u"?sig=123&fbclid=1"_s,
			page + u"?url=https://example.com/&utm_medium=1"_s,
			page + u"?next=/index?a=1&utm_source=x"_s }) {
		assert(CleanTrackingQuery(url, true) == url);
	}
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
	TestCleanLinks();
	TestRows();
	TestChannels();
	TestMd3();
	std::puts("HeartGram settings links: OK");
}
