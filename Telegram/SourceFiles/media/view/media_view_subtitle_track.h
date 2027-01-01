#pragma once

#include <QtCore/QString>
#include <QtGui/QImage>

#include <vector>

namespace Media::View::Subtitles {

struct Cue {
	qint64 start = 0;
	qint64 end = 0;
	QString text;
	int highlight = 0;
	int length = 0;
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
		qreal ratio);

private:
	Cue _cue;
	int _width = 0;
	int _size = 0;
	QImage _image;

};

} // namespace Media::View::Subtitles
