#include "media/view/media_view_subtitle_track.h"

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QStringDecoder>
#include <QtGui/QFontMetricsF>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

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

void Label::prepare(const Cue &cue, int width, int size, qreal ratio) {
	_width = width;
	_size = size;
	const auto pad = size / 2;
	const auto limit = std::min(width, 29 * size) - 2 * pad;
	if (limit < size || cue.text.isEmpty()) {
		_base = _image = QImage();
		return;
	}
	auto font = QFont();
	font.setPixelSize(size);
	font.setWeight(QFont::Bold);
	auto text = cue.text;
	text.replace(QChar(u'\n'), QChar(QChar::LineSeparator));
	// Balance two spoken lines without changing the character offsets.
	if (cue.length && text.size() <= 64 && !text.contains(QChar::LineSeparator)) {
		const auto metrics = QFontMetricsF(font);
		if (metrics.horizontalAdvance(text) > limit) {
			auto best = qreal(limit) + 1;
			auto split = -1;
			for (auto i = 1; i < text.size() - 1; ++i) {
				if (text[i] != QChar(u' ')) {
					continue;
				}
				const auto span = std::max(
					metrics.horizontalAdvance(text.left(i)),
					metrics.horizontalAdvance(text.mid(i + 1)));
				if (span <= limit && span < best) {
					best = span;
					split = i;
				}
			}
			if (split >= 0) {
				text[split] = QChar(QChar::LineSeparator);
			}
		}
	}
	auto &layout = _layout;
	layout.setFont(font);
	layout.setText(text);
	layout.setCacheEnabled(true);
	auto option = QTextOption(Qt::AlignHCenter);
	option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
	layout.setTextOption(option);
	layout.beginLayout();
	auto y = pad / 2.;
	auto widest = qreal(0);
	const auto lines = cue.length ? 3 : 4;
	for (auto i = 0; i != lines; ++i) {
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
	const auto h = int(std::ceil(y + pad / 2.));
	_base = QImage(QSize(w, h) * ratio, QImage::Format_ARGB32_Premultiplied);
	_base.setDevicePixelRatio(ratio);
	_base.fill(Qt::transparent);
	auto p = QPainter(&_base);
	p.setRenderHint(QPainter::Antialiasing);
	_shift = (w - limit) / 2.;
	auto frame = QPainterPath();
	frame.setFillRule(Qt::WindingFill);
	for (auto i = 0; i < layout.lineCount(); ++i) {
		const auto line = layout.lineAt(i);
		const auto span = std::min(qreal(limit), line.naturalTextWidth()) + 2 * pad;
		frame.addRoundedRect(
			QRectF((w - span) / 2, line.y() - pad / 2., span, line.height() + pad),
			pad,
			pad);
	}
	p.fillPath(frame, QColor(0, 0, 0, 127));
	p.setPen(Qt::white);
	layout.draw(&p, QPointF(_shift, 0));
}

void Label::locateWord(const Cue &cue) {
	for (auto i = 0; i < _layout.lineCount(); ++i) {
		const auto line = _layout.lineAt(i);
		if (cue.highlight >= line.textStart()
			&& cue.highlight < line.textStart() + line.textLength()) {
			const auto bounds = [&](int start, int end) {
				const auto a = _shift + line.cursorToX(start);
				const auto b = _shift + line.cursorToX(end);
				const auto gap = _size * .14;
				return QRectF(
					std::min(a, b) - gap,
					line.y(),
					std::abs(a - b) + gap * 2,
					line.height());
			};
			_word = bounds(cue.highlight, cue.highlight + cue.length);
			if (cue.previous >= line.textStart() && cue.previous < cue.highlight) {
				const auto space = cue.text[cue.highlight - 1].isSpace();
				_from = bounds(cue.previous, cue.highlight - int(space));
			}
		}
	}
}

const QImage &Label::render(
		const Cue &cue,
		int width,
		int size,
		qreal ratio,
		qint64 elapsed) {
	// Only the word bounds change while the same phrase is playing.
	const auto changed = _base.isNull() || _width != width || _size != size
		|| _base.devicePixelRatio() != ratio || _cue.text != cue.text
		|| bool(_cue.length) != bool(cue.length);
	if (changed) {
		prepare(cue, width, size, ratio);
	}
	if (changed || _cue.highlight != cue.highlight
		|| _cue.length != cue.length || _cue.previous != cue.previous) {
		_cue = cue;
		_phase = -1;
		_word = _from = {};
		if (cue.length && !_base.isNull()) {
			locateWord(cue);
		}
	}
	if (_word.isEmpty()) {
		return _base;
	}
	// The media clock drives the highlight, including pause, seek and speed changes.
	const auto slide = !_from.isEmpty();
	const auto duration = slide ? 240 : 220;
	const auto phase = int(std::clamp<qint64>(elapsed, 0, duration));
	if (phase == _phase) {
		return _image;
	}
	_phase = phase;
	const auto t = 1. - std::pow(1. - phase / double(duration), 5);
	const auto scale = slide ? 1. - .2 * std::sin(3.14159265 * t) : .75 + .25 * t;
	const auto center = slide ? _from.center() * (1. - t) + _word.center() * t : _word.center();
	const auto span = slide ? std::lerp(_from.width(), _word.width(), t) : _word.width();
	auto rect = QRectF(0, 0, span * scale, _word.height() * scale);
	rect.moveCenter(center);
	_image = _base.copy();
	auto p = QPainter(&_image);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(255, 255, 255, qRound(76 * (slide ? 1. : t))));
	p.drawRoundedRect(rect, size * .25, size * .25);
	return _image;
}

} // namespace Media::View::Subtitles
