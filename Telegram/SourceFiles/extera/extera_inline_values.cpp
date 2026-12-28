#include "extera/extera_inline_values.h"

#include "extera/extera_inline_data.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLocale>
#include <QtCore/QRegularExpression>
#include <QtCore/QTimeZone>

#include <algorithm>
#include <cmath>

namespace Extera::Inline {
namespace {

using namespace Qt::StringLiterals;
using Data::Kind;
using Data::System;
using Data::Unit;

const auto kAmount = uR"([-+−]?(?:\d{1,3}(?:,\d{3}){1,3}\.\d{1,8}|\d{1,12}(?:[ \x{00a0}\x{202f}]\d{3}){0,3}(?:[.,]\d{1,8})?))"_s;
const auto kSymbol = uR"(S\$|⭐\x{fe0f}?|[$€₽£¥₸₴₺₹₪₩₾₼֏₫฿₱₦₿★])"_s;
const auto kName = uR"([℃℉]|°[CFKСФК]|fl\hoz|pound\hsterling|фунтов\hстерлингов|\p{L}{1,18}(?:[²2]|/\p{L}{1,3})?)"_s;
const auto kClock = uR"((?:[01]?\d|2[0-3]):[0-5]\d)"_s;
const auto kOffset = uR"((?:UTC|GMT|MSK|МСК)(?:[+−-](?:1[0-4]|0?\d)(?::[0-5]\d)?)?)"_s;
const auto kZone = kOffset + u"|PST|PDT|EST|EDT|CST|CDT|CET|CEST|EET|EEST|JST|IST|BST|KST|MST|MDT"_s;
const auto kBoundary = uR"((?<![\p{L}\d_./,:@#]))"_s;
// Price periods like USD/day are outside the amount. Preserve km/h and км/ч.
const auto kPriceCode = uR"([A-Z]{3,4}(?=/(?:day|yr|mo|hr|мес|год|ч|час)(?!\p{L})))"_s;
const auto kQuantity = u"([-+−]?(?:"_s + kSymbol + uR"(|[A-Z]{3,4}))\h?()"_s
	+ kAmount + uR"()(?![.,:]\d)|()"_s + kAmount
	+ uR"()\h?()"_s + kSymbol + u"|"_s + kPriceCode + u"|"_s + kName + u")"_s;

QString Currency(QStringView raw) {
	static const auto aliases = [] {
		auto result = QHash<QString, QString>();
		for (const auto &row : Data::Money) {
			const auto code = row.code.toString();
			result.insert(code.toLower(), code);
			for (const auto word : row.aliases.tokenize(u'|', Qt::SkipEmptyParts)) {
				result.insert(word.toString().toLower(), code);
			}
		}
		return result;
	}();
	const auto word = raw.toString().toLower();
	if ((word == u"try" || word == u"sol" || word == u"ton")
			&& raw != word.toUpper()) {
		return {};
	}
	return aliases.value(word);
}

const Unit *ByCode(QStringView code) {
	for (const auto &unit : Data::Measures) {
		if (unit.code == code) {
			return &unit;
		}
	}
	return nullptr;
}

const Unit *Measure(QStringView raw, bool explicitTarget = false) {
	static const auto aliases = [] {
		auto result = QHash<QString, const Unit*>();
		for (const auto &unit : Data::Measures) {
			for (const auto word : unit.aliases.tokenize(u'|')) {
				result.insert(word.toString(), &unit);
			}
		}
		return result;
	}();
	const auto word = raw.toString().toLower();
	return (explicitTarget && word == u"in") ? ByCode(u"in") : aliases.value(word);
}

QString Format(double value, int digits, QChar separator, bool grouping) {
	if (!std::isfinite(value) || std::abs(value) >= 1e15) {
		return {};
	}
	const auto magnitude = std::abs(value);
	if (magnitude > 0. && (digits < 0
			|| (digits == 0 ? magnitude < .5 : magnitude < .005))) {
		const auto significant = (digits == -2) ? 3 : 6;
		digits = std::clamp(significant - 1 - int(std::floor(
			std::log10(magnitude))), 0, 18);
	}
	auto text = QString::number(magnitude, 'f', std::max(0, digits));
	if (digits > 0) {
		while (text.endsWith(u'0')) {
			text.chop(1);
		}
		if (text.endsWith(u'.')) {
			text.chop(1);
		}
	}
	if (text == u"0" && magnitude > 0.) {
		return {};
	}
	if (grouping) {
		const auto end = text.indexOf(u'.');
		for (auto i = ((end < 0) ? text.size() : end) - 3; i > 0; i -= 3) {
			text.insert(i, QChar(0x202F));
		}
	}
	if (value < 0.) {
		text.prepend(u'-');
	}
	return text.replace(u'.', separator);
}

QString Display(
		double value,
		const Unit &unit,
		const Options &options,
		QChar separator) {
	const auto text = Format(value, std::abs(value) < 1. ? -2 : 2,
		separator, options.grouping);
	if (text.isEmpty()) {
		return {};
	}
	return text + u' ' + (options.cyrillic ? unit.cyrillic : unit.label);
}

QString Duration(double seconds, const Options &options) {
	if (std::abs(seconds) < 1. || std::abs(seconds) >= 1e12
			|| std::abs(seconds - std::round(seconds)) > 1e-6) {
		return {};
	}
	auto left = qint64(std::round(std::abs(seconds)));
	auto parts = QStringList();
	for (const auto code : { u"d", u"h", u"min", u"s" }) {
		const auto unit = ByCode(code);
		const auto n = left / qint64(unit->scale);
		left %= qint64(unit->scale);
		if (n > 0) {
			parts.push_back(Display(double(n), *unit, options, u'.'));
		}
	}
	return (seconds < 0 ? u"-"_s : QString()) + parts.join(u' ');
}

QString ConvertUnit(
		double amount,
		const Unit &source,
		QStringView target,
		const Options &options,
		QChar separator,
		bool preview) {
	const auto preferred = options.imperial ? System::Imperial : System::Metric;
	const auto local = (source.system == preferred);
	if (!preview && (local || source.system == System::Other)) {
		return {};
	}
	const auto base = amount * source.scale + source.offset;
	auto to = ByCode(source.counterpart);
	if (!target.isEmpty()) {
		to = Measure(target, true);
	} else if (preview && source.kind == Kind::Duration) {
		const auto result = Duration(base, options);
		return (result == Display(amount, source, options, separator))
			? QString()
			: result;
	} else if (preview && local && (source.kind == Kind::Length
			|| source.kind == Kind::Volume || source.kind == Kind::Area
			|| source.kind == Kind::Mass)) {
		const auto best = [&]() -> const Unit* {
			auto found = static_cast<const Unit*>(nullptr);
			for (const auto &unit : Data::Measures) {
				if (unit.kind != source.kind || unit.system != source.system
					|| unit.code == source.code || unit.code == u"yd") {
					continue;
				}
				const auto n = std::abs(base / unit.scale);
				if (n >= .1 && n < 1000. && (!found || unit.scale > found->scale)) {
					found = &unit;
				}
			}
			return found;
		}();
		if (best) {
			to = best;
		}
	}
	if (!to || to->kind != source.kind || to->code == source.code) {
		return {};
	}
	return Display((base - to->offset) / to->scale, *to, options, separator);
}

std::optional<Hit> Quantity(
		QStringView number,
		QStringView name,
		QStringView target,
		const Options &options,
		bool prefix,
		bool preview) {
	const auto signedPrefix = prefix && (name.startsWith(u'+')
		|| name.startsWith(u'-') || name.startsWith(u'−'));
	const auto negative = signedPrefix && !name.startsWith(u'+');
	if (signedPrefix) {
		name = name.sliced(1);
	}
	const auto code = options.currency.isEmpty() ? QString() : Currency(name);
	const auto unit = (options.units && !prefix && code.isEmpty())
		? Measure(name, preview)
		: nullptr;
	if (!unit && code.isEmpty()) {
		return std::nullopt;
	}
	auto raw = number.toString().remove(u' ').remove(QChar(0xA0))
		.remove(QChar(0x202F)).replace(u'−', u'-');
	const auto comma = raw.indexOf(u',');
	const auto first = (raw.startsWith(u'+') || raw.startsWith(u'-')) ? 1 : 0;
	if (signedPrefix && first) {
		return std::nullopt;
	}
	if (comma > first && raw.size() - comma == 4 && comma - first <= 3
			&& raw[first] != u'0') {
		return std::nullopt;
	}
	const auto dot = raw.contains(u'.');
	if (dot) {
		raw.remove(u',');
	} else {
		raw.replace(u',', u'.');
	}
	auto ok = false;
	const auto amount = (negative ? -1. : 1.) * raw.toDouble(&ok);
	if (!ok || !std::isfinite(amount) || std::abs(amount) >= 1e15) {
		return std::nullopt;
	}
	auto result = Hit();
	result.separator = options.separator.isNull()
		? ((!dot && (comma >= 0 || options.cyrillic)) ? u',' : u'.')
		: options.separator;
	if (unit) {
		result.converted = ConvertUnit(
			amount, *unit, target, options, result.separator, preview);
		if (result.converted.isEmpty()) {
			return std::nullopt;
		}
	} else {
		result.target = !target.isEmpty() ? Currency(target)
			: (code == u"RUB" && options.currency == code)
			? options.rubTarget
			: options.currency;
		if (result.target.isEmpty() || result.target == code) {
			return std::nullopt;
		}
		result.currency = code;
		result.amount = amount;
		result.grouping = options.grouping;
	}
	return result;
}

QTimeZone Zone(QString name) {
	name = name.toLower().replace(u'ё', u'е').replace(u'−', u'-');
	static const auto offset = QRegularExpression(
		uR"(^(utc|gmt|msk|мск)([+-])(\d{1,2})(?::([0-5]\d))?$)"_s);
	if (const auto match = offset.match(name); match.hasMatch()) {
		const auto moscow = match.capturedView(1) == u"мск"
			|| match.capturedView(1) == u"msk";
		const auto minutes = (moscow ? 180 : 0)
			+ ((match.capturedView(2) == u"-") ? -1 : 1)
			* (match.capturedView(3).toInt() * 60 + match.capturedView(4).toInt());
		return (std::abs(minutes) <= 14 * 60)
			? QTimeZone::fromSecondsAheadOfUtc(minutes * 60)
			: QTimeZone();
	}
	static const auto aliases = [] {
		auto result = QHash<QString, QByteArray>();
		for (const auto &zone : Data::Zones) {
			for (const auto key : zone.aliases.tokenize(u'|')) {
				result.insert(key.toString().replace(u'-', u' '), QByteArray(zone.id));
			}
		}
		return result;
	}();
	const auto id = aliases.value(name.replace(u'-', u' '));
	if (id.isEmpty()) {
		return {};
	}
	const auto zone = QTimeZone(id);
	return (!zone.isValid() && id == "Europe/Kyiv")
		? QTimeZone(QByteArrayLiteral("Europe/Kiev"))
		: zone;
}

QString Time(
		QString clock,
		const QString &from,
		const QString &to,
		const Options &options) {
	if (!options.timeZones) {
		return {};
	}
	const auto now = options.now.isValid()
		? options.now
		: QDateTime::currentDateTime();
	const auto local = now.timeZone();
	const auto source = from.isEmpty() ? local : Zone(from);
	const auto target = to.isEmpty() ? local : Zone(to);
	if (!source.isValid() || !target.isValid()) {
		return {};
	}
	clock = clock.toLower().remove(u' ');
	if (clock == u"now" || clock == u"сейчас" || clock == u"зараз") {
		return (!to.isEmpty() && from.isEmpty())
			? now.toTimeZone(target).time().toString(u"HH:mm"_s)
			: QString();
	}
	const auto meridiem = clock.endsWith(u"am") || clock.endsWith(u"pm");
	const auto pm = clock.endsWith(u"pm");
	if (meridiem) {
		clock.chop(2);
	}
	const auto colon = clock.indexOf(u':');
	auto hour = clock.left((colon < 0) ? clock.size() : colon).toInt();
	const auto minute = (colon < 0) ? 0 : clock.mid(colon + 1).toInt();
	if (meridiem) {
		if (hour < 1 || hour > 12) {
			return {};
		}
		hour = hour % 12 + (pm ? 12 : 0);
	} else if (colon < 0 && from.isEmpty()) {
		return {};
	}
	const auto time = QTime(hour, minute);
	if (!time.isValid()) {
		return {};
	}
	if (from.isEmpty() && to.isEmpty()) {
		return meridiem ? time.toString(u"HH:mm"_s) : QString();
	}
	const auto date = now.toTimeZone(source).date();
	const auto there = QDateTime(date, time, source);
	if (!there.isValid() || there.time() != time) {
		return {};
	}
	const auto here = there.toTimeZone(target);
	if (!here.isValid() || here.offsetFromUtc() == there.offsetFromUtc()) {
		return {};
	}
	const auto days = date.daysTo(here.date());
	const auto format = meridiem ? u"h:mm ap"_s : u"HH:mm"_s;
	const auto result = here.time().toString(format);
	return result + (days > 0 ? u" (+%1)"_s.arg(days)
		: days < 0 ? u" (%1)"_s.arg(days)
		: QString());
}

bool InsideLink(QStringView text, int start) {
	const auto left = text.mid(std::max(0, start - 256), std::min(start, 256));
	for (auto i = left.size(); i > 0; --i) {
		const auto ch = left[i - 1];
		if (ch.isSpace()) {
			break;
		} else if (ch == u'/' || ch == u'@' || ch == u'?' || ch == u'#') {
			return true;
		}
	}
	return false;
}

QString TimePreview(const QString &body, const Options &options) {
	static const auto pattern = QRegularExpression(kBoundary
		+ uR"(((?:[01]?\d|2[0-3])(?::[0-5]\d)?(?:\h?[ap]m)?|now|сейчас|зараз))"_s
		+ uR"((?:\h*(?:(?:по|за)\h+)?((?!(?:to|in|в|у|во)\h)(?:)"_s
		+ kOffset + uR"(|[\p{L}-]+(?:\h[\p{L}-]+){0,2}?)))?)"_s
		+ uR"((?:\h+(?:to|in|в|у|во)\h+(.+))?$)"_s,
		QRegularExpression::CaseInsensitiveOption);
	const auto m = pattern.match(body);
	return (m.hasMatch() && !InsideLink(body, int(m.capturedStart())))
		? Time(m.captured(1), m.captured(2), m.captured(3), options)
		: QString();
}

class MathParser final {
public:
	explicit MathParser(const QString &text) : _text(text) {
	}

	[[nodiscard]] std::optional<double> parse() {
		const auto result = expression();
		skipSpaces();
		if (!result || _position != _text.size()) {
			return std::nullopt;
		}
		return result;
	}

private:
	[[nodiscard]] static std::optional<double> checked(double value) {
		return std::isfinite(value) ? std::make_optional(value) : std::nullopt;
	}

	void skipSpaces() {
		while (_position < _text.size() && _text[_position].isSpace()) {
			++_position;
		}
	}

	[[nodiscard]] bool take(QChar ch) {
		skipSpaces();
		if (_position < _text.size() && _text[_position] == ch) {
			++_position;
			return true;
		}
		return false;
	}

	[[nodiscard]] std::optional<double> number() {
		skipSpaces();
		const auto start = _position;
		while (_position < _text.size()
			&& (_text[_position].isDigit()
				|| _text[_position] == '.'
				|| _text[_position] == ',')) {
			++_position;
		}
		if (start == _position) {
			return std::nullopt;
		}
		auto ok = false;
		const auto value = _text.mid(start, _position - start).replace(
			',',
			'.').toDouble(&ok);
		return ok ? std::make_optional(value) : std::nullopt;
	}

	[[nodiscard]] bool takeWord(const QString &word) {
		skipSpaces();
		if (_text.mid(_position, word.size()).compare(
				word,
				Qt::CaseInsensitive) == 0) {
			_position += word.size();
			return true;
		}
		return false;
	}

	[[nodiscard]] std::optional<double> root(int degree) {
		const auto value = factor();
		if (!value || (degree == 2 && *value < 0.)) {
			return std::nullopt;
		}
		return (degree == 2) ? std::sqrt(*value) : std::cbrt(*value);
	}

	[[nodiscard]] std::optional<double> factor() {
		if (take('-')) {
			const auto value = factor();
			return value ? std::make_optional(-*value) : std::nullopt;
		} else if (take(QChar(0x221A)) || takeWord(u"sqrt"_s)) {
			return root(2);
		} else if (take(QChar(0x221B)) || takeWord(u"cbrt"_s)) {
			return root(3);
		} else if (take('(')) {
			const auto value = expression();
			return (value && take(')')) ? value : std::nullopt;
		}
		return number();
	}

	[[nodiscard]] std::optional<double> power() {
		auto left = factor();
		if (left && take('^')) {
			const auto right = power();
			return right
				? checked(std::pow(*left, *right))
				: std::nullopt;
		}
		return left;
	}

	[[nodiscard]] std::optional<double> term() {
		auto left = power();
		while (left) {
			if (take('*') || take(QChar(0x00D7))) {
				const auto right = power();
				left = right ? checked(*left * *right) : std::nullopt;
			} else if (take('/') || take(QChar(0x00F7))) {
				const auto right = power();
				left = (right && *right != 0.)
					? checked(*left / *right)
					: std::nullopt;
			} else if (take('%')) {
				const auto right = power();
				left = (right && *right != 0.)
					? std::make_optional(std::fmod(*left, *right))
					: std::nullopt;
			} else {
				break;
			}
		}
		return left;
	}

	[[nodiscard]] std::optional<double> expression() {
		auto left = term();
		while (left) {
			if (take('+')) {
				const auto right = term();
				left = right ? checked(*left + *right) : std::nullopt;
			} else if (take('-')) {
				const auto right = term();
				left = right ? checked(*left - *right) : std::nullopt;
			} else {
				break;
			}
		}
		return left;
	}

	const QString _text;
	int _position = 0;

};

} // namespace

QStringList Currencies() {
	auto result = QStringList();
	for (const auto &entry : Data::Money) {
		result.push_back(entry.code.toString());
	}
	return result;
}

QString LocalCurrency(const QString &country) {
	const auto territory = QLocale::codeToTerritory(country);
	if (territory != QLocale::AnyTerritory) {
		const auto locales = QLocale::matchingLocales(
			QLocale::AnyLanguage, QLocale::AnyScript, territory);
		for (const auto &locale : locales) {
			const auto code = Currency(locale.currencySymbol(QLocale::CurrencyIsoCode));
			if (!code.isEmpty()) {
				return code;
			}
		}
	}
	const auto fallback = Currency(QLocale::system().currencySymbol(QLocale::CurrencyIsoCode));
	return fallback.isEmpty() ? u"USD"_s : fallback;
}

std::vector<Hit> Find(
		QStringView text,
		const Options &options,
		std::span<const Range> excluded) {
	auto result = std::vector<Hit>();
	if (text.size() < 2 || (options.currency.isEmpty()
			&& !options.units && !options.timeZones)) {
		return result;
	}
	static const auto pattern = QRegularExpression(kBoundary
		+ u"(?:("_s + kClock + uR"()\h?()"_s + kZone + uR"()(?![+−-]|:\d)|)"_s
		+ kQuantity + uR"()(?![\p{L}\d_]))"_s,
		QRegularExpression::CaseInsensitiveOption);
	auto cursor = 0;
	auto skip = size_t(0);
	while (cursor < text.size() && result.size() < 32) {
		const auto m = pattern.matchView(text, cursor);
		if (!m.hasMatch()) {
			break;
		}
		const auto start = int(m.capturedStart());
		const auto end = int(m.capturedEnd());
		cursor = end;
		while (skip < excluded.size() && excluded[skip].to <= start) {
			++skip;
		}
		if ((skip < excluded.size() && excluded[skip].from < end)
			|| InsideLink(text, start)) {
			if (m.hasCaptured(3)) {
				cursor = int(m.capturedStart(4));
			}
			continue;
		}
		auto hit = std::optional<Hit>();
		if (m.hasCaptured(1)) {
			auto time = Time(m.captured(1), m.captured(2), {}, options);
			if (!time.isEmpty()) {
				hit.emplace().converted = std::move(time);
			}
		} else {
			const auto prefix = m.hasCaptured(3);
			hit = Quantity(
				m.capturedView(prefix ? 4 : 5),
				m.capturedView(prefix ? 3 : 6),
				{},
				options,
				prefix,
				false);
			if (!hit && prefix) {
				cursor = int(m.capturedStart(4));
			}
		}
		if (hit) {
			hit->range = { start, end };
			result.push_back(std::move(*hit));
		}
	}
	return result;
}

std::optional<QString> MathPreview(QStringView text) {
	if (!text.endsWith(u'=')) {
		return std::nullopt;
	}
	const auto body = text.chopped(1);
	// Parse one complete formula. Retrying suffixes after a failure can
	// silently turn e.g. "10/0+2=" into "0+2=".
	auto start = body.size();
	auto hasOperator = false;
	while (start > 0) {
		const auto ch = body[start - 1];
		if (ch == u'\n' || ch == u'\r') {
			break;
		} else if (ch.isDigit() || ch.isSpace() || ch == u'(' || ch == u')') {
			--start;
		} else if (ch == u'.' || ch == u',') {
			if (start < body.size() && body[start].isSpace()
					&& start > 1 && body[start - 2].isLetter()) {
				break;
			}
			--start;
		} else if (QStringView(u"+-*/^%\u00D7\u00F7\u221A\u221B").contains(ch)) {
			hasOperator = true;
			--start;
		} else if (body.left(start).endsWith(u"sqrt"_s, Qt::CaseInsensitive)
				|| body.left(start).endsWith(u"cbrt"_s, Qt::CaseInsensitive)) {
			hasOperator = true;
			start -= 4;
		} else {
			if (ch.isLetter() && start < body.size() && !body[start].isSpace()) {
				return std::nullopt;
			}
			break;
		}
		if (body.size() - start > 256) {
			return std::nullopt;
		}
	}
	if (!hasOperator || InsideLink(body, int(start))) {
		return std::nullopt;
	}
	const auto value = MathParser(body.mid(start).toString()).parse();
	if (!value || !std::isfinite(*value)) {
		return std::nullopt;
	}
	return QString::number(*value, 'g', 15);
}

QString Insertion(QStringView text, QString value) {
	// Match Android's MathExpression.insertTextFor for both math and conversions.
	if (text.size() >= 2 && text.endsWith(u'=') && !value.isEmpty()) {
		const auto before = text[text.size() - 2];
		if (before == u' ' || before == u'\t' || before == QChar(0x00A0)) {
			value.prepend(u' ');
		}
	}
	return value;
}

std::optional<Hit> Preview(QStringView text, const Options &options) {
	if (!text.endsWith(u'=')) {
		return std::nullopt;
	}
	text.chop(1);
	const auto start = text.lastIndexOf(u'\n') + 1;
	auto tail = text.sliced(start).trimmed();
	if (tail.size() > 160) {
		tail = tail.right(160);
		const auto space = tail.indexOf(u' ');
		if (space < 0) {
			return std::nullopt;
		}
		tail = tail.sliced(space + 1);
	}
	const auto body = tail.toString();
	if (options.timeZones) {
		const auto value = TimePreview(body, options);
		if (!value.isEmpty()) {
			auto hit = Hit();
			hit.converted = value;
			return hit;
		}
	}
	static const auto pattern = QRegularExpression(kBoundary
		+ u"(?:"_s + kQuantity + uR"()(?:\h*(?:→|\h(?:in|to|в|до|у)\h)\h*()"_s
		+ kSymbol + u"|"_s + kName + uR"())?$)"_s,
		QRegularExpression::CaseInsensitiveOption);
	const auto m = pattern.match(body);
	if (!m.hasMatch() || InsideLink(body, int(m.capturedStart()))) {
		return std::nullopt;
	}
	const auto prefix = m.hasCaptured(1);
	return Quantity(
		m.capturedView(prefix ? 2 : 3),
		m.capturedView(prefix ? 1 : 4),
		m.capturedView(5),
		options,
		prefix,
		true);
}

Rates ParseRates(const QByteArray &json) {
	const auto object = QJsonDocument::fromJson(json).object().value(u"data").toObject();
	if (object.value(u"currency").toString() != u"USD") {
		return {};
	}
	const auto raw = object.value(u"rates").toObject();
	auto result = Rates();
	for (const auto &entry : Data::Money) {
		const auto value = raw.value(entry.code);
		const auto rate = value.isDouble() ? value.toDouble() : value.toString().toDouble();
		if (rate > 0. && std::isfinite(rate)) {
			result.insert(entry.code.toString(), rate);
		}
	}
	return result;
}

QString Convert(const Hit &hit, const Rates &rates, double usdPerStar) {
	if (hit.currency.isEmpty()) {
		return hit.converted;
	}
	const auto rate = [&](const QString &code) {
		if (code == u"USD") {
			return 1.;
		} else if (code == u"XTR") {
			return (usdPerStar > 0.) ? (1. / usdPerStar) : 0.;
		}
		return rates.value(code);
	};
	const auto from = rate(hit.currency);
	const auto to = rate(hit.target);
	if (from <= 0. || to <= 0. || !std::isfinite(from) || !std::isfinite(to)) {
		return {};
	}
	const auto crypto = (hit.target == u"BTC" || hit.target == u"ETH"
		|| hit.target == u"SOL" || hit.target == u"TON");
	const auto digits = (hit.target == u"XTR") ? 0 : crypto ? -1 : 2;
	const auto number = Format(
		hit.amount / from * to, digits, hit.separator, hit.grouping);
	if (!number.isEmpty()) {
		for (const auto &entry : Data::Money) {
			if (entry.code == hit.target) {
				return number + u' ' + entry.label;
			}
		}
	}
	return {};
}

} // namespace Extera::Inline
