#pragma once

#include <QtGui/QColor>
#include <QtGui/QImage>

class QPainter;

namespace Ui {

struct RainSource {
	QImage frame;
	QRectF source;
	QRectF target;
	QColor tint;
};

class WallpaperRain;

class RainLens final {
public:
	void paint(QPainter &p, const WallpaperRain &rain, const RainSource &source);

private:
	QImage _tiles;
	QImage _result;
};

} // namespace Ui
