#pragma once

#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QStringList>

#include <optional>
#include <span>
#include <vector>

namespace Extera::Inline {

struct Options {
	QString currency;
	QString rubTarget;
	bool units = false;
	bool imperial = false;
	bool timeZones = false;
	bool cyrillic = false;
	bool grouping = false;
	QChar separator;
	QDateTime now;
};

struct Range {
	int from = 0;
	int to = 0;
};

using Rates = QHash<QString, double>;

struct Hit {
	Range range;
	QString converted;
	QString currency;
	QString target;
	double amount = 0.;
	QChar separator;
	bool grouping = false;
};

[[nodiscard]] QStringList Currencies();
[[nodiscard]] QString LocalCurrency(const QString &country);
[[nodiscard]] std::vector<Hit> Find(
	QStringView text,
	const Options &options,
	std::span<const Range> excluded = {});
[[nodiscard]] std::optional<QString> MathPreview(QStringView text);
[[nodiscard]] QString Insertion(QStringView text, QString value);
[[nodiscard]] std::optional<Hit> Preview(
	QStringView text,
	const Options &options);
[[nodiscard]] Rates ParseRates(const QByteArray &json);
[[nodiscard]] QString Convert(
	const Hit &hit,
	const Rates &rates,
	double usdPerStar);

} // namespace Extera::Inline
