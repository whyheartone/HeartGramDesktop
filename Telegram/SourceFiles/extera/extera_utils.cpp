#include "extera/extera_utils.h"

#include "extera/extera_config.h"

#include <QtCore/QLocale>
#include <QtCore/QTime>

#include <cmath>
#include <QtCore/QRegularExpression>

namespace Extera {
namespace {


[[nodiscard]] QString FormatWithSeconds(QString format) {
	if (format.contains(u"ss"_q)) {
		return format;
	}
	const auto minutes = format.indexOf(u"mm"_q);
	if (minutes < 0) {
		return format;
	}
	format.insert(minutes + 2, u":ss"_q);
	return format;
}

} // namespace

QString FormatTime(const QTime &time) {
	const auto locale = QLocale();
	if (!Bool(u"time_with_seconds"_q)) {
		return locale.toString(time, QLocale::ShortFormat);
	}
	return locale.toString(
		time,
		FormatWithSeconds(locale.timeFormat(QLocale::ShortFormat)));
}

const QRegularExpression &ZalgoPattern() {
	static const auto result = QRegularExpression(
		u"\\p{Mn}{3,}|[\\x{202A}-\\x{202E}\\x{2066}-\\x{2069}"
		"\\x{200E}\\x{200F}\\x{061C}]"_q,
		QRegularExpression::UseUnicodePropertiesOption);
	return result;
}

bool HasZalgo(const QString &text) {
	return Bool(u"filter_zalgo"_q) && ZalgoPattern().match(text).hasMatch();
}

QString FilterZalgo(QString text) {
	if (HasZalgo(text)) {
		text.remove(ZalgoPattern());
	}
	return text;
}

} // namespace Extera

namespace Extera::Volume {
namespace {

auto RememberedValue = 0.9;

} // namespace

bool Separate() {
	return Bool(u"separate_volumes"_q);
}

float64 Voice() {
	return std::clamp(Int(u"voice_volume"_q) / 100., 0., 1.);
}

void SetVoice(float64 value) {
	Config::Instance().setInt(
		u"voice_volume"_q,
		int(std::round(std::clamp(value, 0., 1.) * 100.)));
}

float64 RememberedVoice() {
	return RememberedValue;
}

void SetRememberedVoice(float64 value) {
	if (value > 0.) {
		RememberedValue = value;
	}
}

rpl::producer<> Changes() {
	return rpl::merge(
		Config::Instance().intChanges(u"voice_volume"_q) | rpl::to_empty,
		Config::Instance().boolChanges(u"separate_volumes"_q) | rpl::to_empty);
}

} // namespace Extera::Volume
