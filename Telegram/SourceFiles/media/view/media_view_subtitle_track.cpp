#include "media/view/media_view_subtitle_track.h"

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QStringDecoder>
#include <QtGui/QPainter>
#include <QtGui/QTextLayout>

#include <algorithm>
#include <cmath>

namespace Media::View::Subtitles {
namespace {

[[nodiscard]] qint64 Time(QStringView text) {
	static const auto pattern = QRegularExpression(
		QStringLiteral(R"(^(?:(\d{1,3}):)?([0-5]\d):([0-5]\d)[.,](\d{3})$)"));
	const auto match = pattern.matchView(text);
	if (!match.hasMatch()) {
		return -1;
	}
	return ((match.capturedView(1).toInt() * 60
		+ match.capturedView(2).toInt()) * 60
		+ match.capturedView(3).toInt()) * 1000LL
		+ match.capturedView(4).toInt();
}

[[nodiscard]] QString Plain(QString text) {
	static const auto tags = QRegularExpression(
		QStringLiteral(R"(<(?:/?[a-zA-Z]|\d)[^<>\n]{0,160}>)"));
	return text.remove(tags)
		.replace(QStringLiteral("&lt;"), QStringLiteral("<"))
		.replace(QStringLiteral("&gt;"), QStringLiteral(">"))
		.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "))
		.replace(QStringLiteral("&quot;"), QStringLiteral("\""))
		.replace(QStringLiteral("&amp;"), QStringLiteral("&"))
		.trimmed();
}

} // namespace

Track Parse(const QByteArray &bytes) {
	if (bytes.isEmpty() || bytes.size() > kMaxFileBytes) {
		return {};
	}
	auto decoder = QStringDecoder(QStringConverter::Utf8,
		QStringConverter::Flag::Stateless);
	auto data = QString(decoder.decode(bytes));
	if (decoder.hasError() || data.contains(QChar::Null)) {
		return {};
	}
	data.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
	data.replace(QChar(u'\r'), QChar(u'\n'));
	auto result = Track();
	auto remaining = QStringView(data);
	const auto next = [&] {
		const auto end = remaining.indexOf(QChar(u'\n'));
		const auto line = (end < 0) ? remaining : remaining.left(end);
		remaining = (end < 0) ? QStringView() : remaining.mid(end + 1);
		return line.trimmed();
	};
	while (!remaining.isEmpty()) {
		auto line = next();
		if (line.isEmpty()) {
			continue;
		}
		if (line.startsWith(u"WEBVTT") || line.startsWith(u"NOTE")
			|| line == u"STYLE" || line == u"REGION") {
			while (!remaining.isEmpty() && !next().isEmpty()) {
			}
			continue;
		}
		const auto arrow = line.indexOf(u"-->");
		if (arrow < 0 || line.size() > 512) {
			continue;
		}
		const auto start = Time(line.left(arrow).trimmed());
		auto right = line.mid(arrow + 3).trimmed();
		auto length = 0;
		while (length < right.size() && !right[length].isSpace()) {
			++length;
		}
		const auto end = Time(right.left(length));
		if (start < 0 || end <= start) {
			continue;
		}
		auto body = QString();
		while (!remaining.isEmpty()) {
			line = next();
			if (line.isEmpty()) {
				break;
			}
			if (body.size() + line.size() > 2048) {
				return {};
			}
			if (!body.isEmpty()) {
				body += QChar(u'\n');
			}
			body += line;
		}
		body = Plain(std::move(body));
		if (!body.isEmpty()) {
			if (result.size() >= 50000) {
				return {};
			}
			result.push_back({ start, end, std::move(body) });
		}
	}
	std::stable_sort(result.begin(), result.end(), [](const Cue &a, const Cue &b) {
		return a.start < b.start;
	});
	return result;
}

Track Read(const QString &path) {
	auto file = QFile(path);
	if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
		return {};
	}
	const auto bytes = file.read(kMaxFileBytes + 1);
	return (file.error() == QFile::NoError) ? Parse(bytes) : Track();
}

const Cue *At(const Track &track, qint64 position) {
	auto i = std::upper_bound(
		track.begin(),
		track.end(),
		position,
		[](qint64 time, const Cue &cue) { return time < cue.start; });
	// Overlapping subtitle cues can end out of order.
	for (auto j = 0; j != 8 && i != track.begin(); ++j) {
		if ((--i)->end > position) {
			return &*i;
		}
	}
	return nullptr;
}

const QImage &Label::render(
		const Cue &cue,
		int width,
		int size,
		qreal ratio) {
	if (!_image.isNull() && _width == width && _size == size
		&& _image.devicePixelRatio() == ratio
		&& _cue.highlight == cue.highlight && _cue.length == cue.length
		&& _cue.text == cue.text) {
		return _image;
	}
	_width = width;
	_size = size;
	_cue = cue;
	const auto pad = size / 2;
	const auto limit = std::min(width, 38 * size) - 2 * pad;
	if (limit < size || cue.text.isEmpty()) {
		_image = QImage();
		return _image;
	}
	auto font = QFont();
	font.setPixelSize(size);
	font.setWeight(QFont::DemiBold);
	auto text = cue.text;
	text.replace(QChar(u'\n'), QChar(QChar::LineSeparator));
	auto layout = QTextLayout(text, font);
	auto option = QTextOption(Qt::AlignHCenter);
	option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
	layout.setTextOption(option);
	if (cue.length > 0) {
		auto range = QTextLayout::FormatRange();
		range.start = cue.highlight;
		range.length = cue.length;
		range.format.setForeground(QColor(255, 222, 130));
		layout.setFormats({ range });
	}
	layout.beginLayout();
	auto y = qreal(0);
	auto widest = qreal(0);
	for (auto i = 0; i != 4; ++i) {
		auto line = layout.createLine();
		if (!line.isValid()) {
			break;
		}
		line.setLineWidth(limit);
		line.setPosition(QPointF(0, y));
		y += line.height();
		widest = std::max(widest, line.naturalTextWidth());
	}
	layout.endLayout();
	const auto w = std::min(limit, int(std::ceil(widest))) + 2 * pad;
	const auto h = int(std::ceil(y)) + pad;
	_image = QImage(
		QSize(w, h) * ratio,
		QImage::Format_ARGB32_Premultiplied);
	_image.setDevicePixelRatio(ratio);
	_image.fill(Qt::transparent);
	auto p = QPainter(&_image);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0, 0, 0, 186));
	p.drawRoundedRect(QRectF(0, 0, w, h), pad, pad);
	p.setPen(Qt::white);
	layout.draw(&p, QPointF((w - limit) / 2., pad / 2.));
	return _image;
}

} // namespace Media::View::Subtitles
