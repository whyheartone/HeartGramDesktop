#include "../Telegram/SourceFiles/extera/extera_inline_values.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QTimeZone>

#include <cstdio>

namespace {

using namespace Extera::Inline;
using namespace Qt::StringLiterals;

auto Checks = 0;
auto Failed = 0;

void Check(bool ok, QStringView label) {
	++Checks;
	if (!ok) {
		++Failed;
		std::fprintf(stderr, "Failed: %s\n", label.toUtf8().constData());
	}
}

void TestMath() {
	const auto result = [](QStringView text, QStringView expected) {
		const auto value = MathPreview(text);
		Check(value && *value == expected, text);
	};
	result(u"123+32=", u"155");
	result(u"Итого, 1,5 × 4 =", u"6");
	result(u"sqrt(16) + cbrt(8)=", u"6");
	result(u"Текст 20\n(5-2)^3=", u"27");
	result(u"2^3^2=", u"512");
	result(u"0.1+0.2=", u"0.3");
	result(u"1/10000000000=", u"1e-10");
	result(u"10^300=", u"1e+300");
	for (const auto text : {
		u"10/0+2=", u"10 / 0 + 2 =", u"3 % 0 =", u"sqrt(-1) + 2=",
		u"(10^310)^0=", u"2..5 + 2=", u"1 + (2=", u"3+=", u"1+2",
		u"abc2+3=", u"42=", u"https://example.org/?q=1+2=",
	}) {
		Check(!MathPreview(text), text);
	}
	Check(!MathPreview(QString(256, u'-') + u"1="_s), u"formula length limit");
}

void TestValues() {
	Check(Insertion(u"123+32=", u"155"_s) == u"155", u"compact expression");
	Check(Insertion(u"123 + 32 =", u"155"_s) == u" 155", u"spaced expression");
	Check(Insertion(u"10 mi\u00a0=", u"16 km"_s) == u" 16 km", u"conversion spacing");
	Check(Insertion(u"10 USD\t=", u"900"_s) == u" 900", u"tab before equals");
	Check(Insertion(u"abc\n=", u"42"_s) == u"42", u"new line is not padding");
	Check(Insertion(u"2 + 3 =", {}).isEmpty(), u"missing result");
	auto options = Options{
		.currency = u"RUB"_s,
		.rubTarget = u"USD"_s,
		.units = true,
		.timeZones = true,
		.cyrillic = true,
		.now = QDateTime(QDate(2026, 1, 21), QTime(12, 0), QTimeZone::UTC),
	};
	const auto rates = ParseRates(R"({"data":{"currency":"USD","rates":{
		"RUB":"90","EUR":"0.8","BTC":"0.00001","SGD":"1.2","TON":2,
		"JPY":"0", "GBP":"-5", "CAD":"bad", "KZT":null, "INVALID":"10"
	}}})");
	Check(rates.size() == 5, u"positive supported rates only");
	Check(ParseRates("invalid").isEmpty(), u"bad JSON");
	Check(ParseRates(R"({"data":{"currency":"EUR","rates":{"USD":"1.1"}}})").isEmpty(),
		u"wrong base");
	Check(LocalCurrency(u"RU"_s) == u"RUB", u"RU automatic currency");
	Check(LocalCurrency(u"GB"_s) == u"GBP", u"GB automatic currency");
	Check(LocalCurrency(u"KZ"_s) == u"KZT", u"KZ automatic currency");
	Check(LocalCurrency(u"UA"_s) == u"UAH", u"UA automatic currency");
	const auto message = [&](QStringView text, QStringView expected) {
		const auto hits = Find(text, options);
		const auto actual = hits.size() == 1
			? Convert(hits.front(), rates, .0141)
			: QString();
		if (actual != expected) {
			std::fprintf(stderr, "Got %s, expected %s\n",
				actual.toUtf8().constData(),
				expected.toUtf8().constData());
		}
		Check(hits.size() == 1 && actual == expected, text);
	};
	const auto preview = [&](QStringView text, QStringView expected) {
		const auto hit = Preview(text, options);
		const auto actual = hit ? Convert(*hit, rates, .0141) : QString();
		if (actual != expected) {
			std::fprintf(stderr, "Got %s, expected %s\n",
				actual.toUtf8().constData(),
				expected.toUtf8().constData());
		}
		Check(actual == expected && hit.has_value() == !expected.isEmpty(), text);
	};

	message(u"pay 138 SGD", u"10350 ₽");
	message(u"План ($100/мес.)", u"9000 ₽");
	// Rich paragraphs and table cells each have their own symbol positions.
	const auto cell = QStringView(u"0,7825 USD за 1 SGD");
	const auto values = Find(cell, options);
	Check(values.size() == 2 && values[0].range.from == 0
		&& values[0].range.to == 10 && values[1].range.from == 14
		&& values[1].range.to == cell.size(), u"rich cell ranges");
	const auto linked = Range{ 0, 10 };
	const auto unlinked = Find(cell, options, { &linked, 1 });
	Check(unlinked.size() == 1 && unlinked.front().currency == u"SGD"
		&& unlinked.front().range.from == 14, u"rich cell link exclusion");
	message(u"68,3 ₽", u"0,76 $");
	message(u"Стоимость — 25 USD.", u"2250 ₽");
	message(u"$12.50", u"1125 ₽");
	message(u"−$12.50", u"-1125 ₽");
	message(u"возврат -€2", u"-225 ₽");
	message(u"$-12.5", u"-1125 ₽");
	const auto signedPrice = Find(u"−$12.50", options);
	Check(signedPrice.size() == 1 && signedPrice[0].range.from == 0
		&& signedPrice[0].range.to == 7, u"price includes leading minus");
	message(u"Тариф 10 USD/мес.", u"900 ₽");
	message(u"10 USD/day", u"900 ₽");
	message(u"0,125 BTC", u"1125000 ₽");
	message(u"90 руб.", u"1 $");
	message(u"100 ₽", u"1,11 $");
	options.rubTarget.clear();
	Check(Find(u"100 ₽", options).empty(), u"rubles fallback off");
	preview(u"100 RUB =", {});
	preview(u"90 ₽ в USD =", u"1 $");
	options.rubTarget = u"USD"_s;
	message(u"EUR 10", u"1125 ₽");
	message(u"6,5 евро", u"731,25 ₽");
	message(u"−12.5 €", u"-1406.25 ₽");
	message(u"S$1,000.50", u"75037.5 ₽");
	message(u"1 000 $", u"90000 ₽");
	message(u"1 000 $", u"90000 ₽");
	message(u"1 000 $", u"90000 ₽");
	message(u"TON 3", u"135 ₽");
	message(u"2 GRAM", u"90 ₽");
	message(u"100 звёзд", u"126,9 ₽");
	message(u"100 ⭐️", u"126,9 ₽");
	const auto stars = Find(u"5 XTR", options);
	Check(stars.size() == 1 && Convert(stars[0], rates, 0.).isEmpty(),
		u"no star rate");
	const auto pounds = Find(u"10 GBP", options);
	Check(pounds.size() == 1 && Convert(pounds[0], rates, .0141).isEmpty(),
		u"no exchange rate");
	for (const auto raw : {
			u"1,000 USD", u"1,234,567 USD", u"1222333444555666 USD",
			u"20 try", u"try 25", u"2 sol", u"123 ABC", u"25 USDfoo",
			u"v3.2 USD", u"#50USD", u"https://example.org/?price=$25",
			u"12:65 UTC", u"23:10 UTC+19", u"14:30 UTC+4:90", u"12:00 UTC",
			u"10 кг", u"3 метра", u"10 °C", u"1:25", u"26.02.2026",
			u"hello", u"25 USD2", u"3.5.6 USD", u"email@50USD" }) {
		Check(Find(raw, options).empty(), raw);
	}
	const auto mixed = u"🐈 $25 и 10 ft, потом 12:00 МСК."_s;
	const auto hits = Find(mixed, options);
	Check(hits.size() == 3 && hits[0].range.from == 3 && hits[0].range.to == 6
		&& mixed.mid(hits[1].range.from, hits[1].range.to - hits[1].range.from) == u"10 ft",
		u"UTF-16 independent ranges");
	const auto blocked = std::vector<Range>{ { 0, 5 }, { 10, 11 } };
	Check(Find(mixed, options, blocked).size() == 1, u"partial entity exclusions");
	Check(Find(mixed, {}).empty(), u"default disabled");
	Check(Find(u"$1 "_s.repeated(500), options).size() == 32, u"highlight limit");

	message(u"1 ft", u"0,305 м");
	message(u"5 miles", u"8,05 км");
	message(u"80 mph", u"128,75 км/ч");
	message(u"68 °F", u"20 °C");
	message(u"32℉", u"0 °C");
	message(u"4 lb", u"1,81 кг");
	message(u"1 gallon", u"3,79 л");
	message(u"2 acres", u"0,809 га");
	message(u"3 ft²", u"0,279 м²");
	message(u"00:15 МСК", u"21:15 (-1)");
	message(u"23:10 UTC-4", u"03:10 (+1)");
	message(u"14:45 GMT+5:30", u"09:15");
	message(u"14:45 GMT+05:30", u"09:15");
	message(u"09:30 МСК+2", u"04:30");
	message(u"07:30 PST", u"15:30");

	preview(u"стоимость 25 USD =", u"2250 ₽");
	preview(u"$25 в EUR =", u"20 €");
	preview(u"25 USD→EUR=", u"20 €");
	preview(u"25 USD to BTC =", u"0,00025 BTC");
	preview(u"100 XTR to USD =", u"1,41 $");
	preview(u"10 кг в фунтах =", u"22,05 lb");
	preview(u"1 m to cm =", u"100 см");
	preview(u"2 m in ft =", u"6,56 ft");
	preview(u"1500 м =", u"1,5 км");
	preview(u"9900 с =", u"2 ч 45 мин");
	preview(u"3600s =", u"1 ч");
	preview(u"180 км/ч в м/с =", u"50 м/с");
	preview(u"25 °C to °F =", u"77 °F");
	preview(u"25 °C to USD =", {});
	preview(u"1,000 $ =", {});
	preview(u"1 кг в км =", {});
	preview(u"$15", {});
	preview(u"12:30 по МСК в Нью-Йорке =", u"04:30");
	preview(u"сейчас в Москве =", u"15:00");
	preview(u"6 pm =", u"18:00");
	preview(u"02:15 UTC+3 =", u"23:15 (-1)");
	preview(u"02:15 UTC+03 =", u"23:15 (-1)");
	preview(u"−USD 5 =", u"-450 ₽");
	preview(u"18:00 =", {});
	preview(u"12:60 UTC =", {});
	preview(u"https://example.org/?price=5USD=", {});
	preview(u"https://example.org/?t=12:45MSK=", {});
	preview(u"09:30 МСК+2 =", u"04:30");
	message(u"0,00000001 BTC", u"0,09 ₽");
	message(u"0,00001 EUR", u"0,001125 ₽");
	options.now.setDate(QDate(2026, 7, 21));
	message(u"07:30 PDT", u"14:30");
	options.imperial = true;
	options.cyrillic = false;
	options.currency = u"USD"_s;
	options.separator = u'.';
	options.grouping = true;
	message(u"10,5 кг", u"23.15 lb");
	message(u"100 °C", u"212 °F");
	message(u"100 км/ч", u"62.14 mph");
	message(u"100000 ₽", u"1 111.11 $");
	Check(Find(u"10 ft, 2 lb, $5", options).empty(), u"local units and money");
	options.currency.clear();
	Check(Find(u"99 EUR", options).empty(), u"currency off");
	options.units = false;
	Check(Find(u"99 kg", options).empty(), u"measurements off");
	options.timeZones = false;
	Check(Find(u"12:00 MSK", options).empty(), u"zones off");
	Check(!Preview(u"$10 =", options), u"preview off");
}

} // namespace

int main(int argc, char **argv) {
	QCoreApplication app(argc, argv);
	TestMath();
	TestValues();
	std::printf("Inline values: %d checks, %d failed.\n", Checks, Failed);
	return Failed ? 1 : 0;
}
