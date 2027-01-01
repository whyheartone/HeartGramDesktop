#pragma once

#include <array>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QReadWriteLock>
#include <QtGui/QPainter>
#include <QtSvg/QSvgRenderer>

namespace HeartGramIcons {

inline QJsonObject LoadPack(int index) {
	constexpr auto names = std::array{
		"", "solar", "remix", "lucide", "tabler", "phosphor", "phosphor_fill", "phosphor_duotone"
	};
	if (index <= 0 || index >= int(names.size())) {
		return {};
	}
	auto file = QFile(QStringLiteral(":/gui/heartgram/icons/")
		+ QString::fromLatin1(names[index]) + QStringLiteral(".json"));
	return file.open(QIODevice::ReadOnly)
		? QJsonDocument::fromJson(file.readAll()).object()
		: QJsonObject();
}

struct State {
	QReadWriteLock lock;
	QJsonObject icons;
	QJsonArray svgs;
};

inline State &Current() {
	static State state;
	return state;
}

inline void SetPack(const QJsonObject &pack) {
	auto &state = Current();
	QWriteLocker guard(&state.lock);
	state.icons = pack.value(QStringLiteral("icons")).toObject();
	state.svgs = pack.value(QStringLiteral("svgs")).toArray();
}

inline bool HasIcon(QLatin1StringView key) {
	auto &state = Current();
	QReadLocker guard(&state.lock);
	return state.icons.contains(key);
}

// Return the native mask in data even when no replacement exists.
inline QByteArray TakeReplacement(QByteArray &data) {
	if (!data.startsWith("HG:")) {
		return {};
	}
	const auto end = data.indexOf('\n');
	if (end < 4) {
		return {};
	}
	const auto key = QByteArrayView(data).sliced(3, end - 3);
	data = QByteArray::fromRawData(data.constData() + end + 1, data.size() - end - 1);
	auto &state = Current();
	QReadLocker guard(&state.lock);
	if (state.icons.isEmpty()) {
		return {};
	}
	const auto index = state.icons.value(QLatin1StringView(key.data(), key.size())).toInt(-1);
	return (index >= 0 && index < state.svgs.size())
		? state.svgs.at(index).toString().toUtf8()
		: QByteArray();
}

inline QImage Render(const QByteArray &svg, int w, int h, int ratio) {
	auto renderer = QSvgRenderer(svg);
	if (!renderer.isValid()) {
		return {};
	}
	auto image = QImage(QSize(w, h) * ratio, QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(ratio);
	image.fill(Qt::transparent);
	auto p = QPainter(&image);
	p.setRenderHint(QPainter::Antialiasing);
	renderer.render(&p, QRectF(0, 0, w, h));
	p.end();
	return image;
}

} // namespace HeartGramIcons
