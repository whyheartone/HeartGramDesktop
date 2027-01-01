#pragma once

#include <QtCore/QString>
#include <QtGui/QImage>
#include <QtGui/QTextLayout>

#include <vector>

namespace Media::View::Subtitles {

struct Cue {
	qint64 start = 0;
	qint64 end = 0;
	QString text;
	int highlight = 0;
	int length = 0;
	int previous = -1;
};

using Track = std::vector<Cue>;

inline constexpr auto kMaxFileBytes = 4 * 1024 * 1024;

[[nodiscard]] Track Parse(const QByteArray &bytes);
[[nodiscard]] Track Read(const QString &path);
[[nodiscard]] const Cue *At(const Track &track, qint64 position);

class Label final {
public:
	[[nodiscard]] const QImage &render(
		const Cue &cue,
		int width,
		int size,
		qreal ratio,
		qint64 elapsed = 240);

private:
	void prepare(const Cue &cue, int width, int size, qreal ratio);
	void locateWord(const Cue &cue);

	QTextLayout _layout;
	qreal _shift = 0;
	Cue _cue;
	int _width = 0;
	int _size = 0;
	QImage _base;
	QRectF _word;
	QRectF _from;
	int _phase = -1;
	QImage _image;

};

} // namespace Media::View::Subtitles
