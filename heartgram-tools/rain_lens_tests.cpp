// Standalone Qt Gui test. Link ui/effects/rain_lens.cpp.
#include "../Telegram/SourceFiles/ui/effects/rain_lens.h"
#include "../Telegram/SourceFiles/ui/effects/wallpaper_motion.h"

#include <QtGui/QPainter>
#include <cassert>

int main() {
	auto clock = Ui::WallpaperMotion();
	auto rain = Ui::WallpaperRain();
	auto lens = Ui::RainLens();
	const auto size = QSize(720, 480);
	rain.layout(clock, { size, 1., 150 }, .2, 0);
	auto frame = QImage(size, QImage::Format_RGB32);
	auto layer = QImage(size, QImage::Format_ARGB32_Premultiplied);
	const auto draw = [&](QRectF target) {
		layer.fill(Qt::transparent);
		auto p = QPainter(&layer);
		p.setOpacity(.7);
		lens.paint(p, rain, { frame, frame.rect(), target });
		assert(p.opacity() == .7);
	};
	for (const auto color : { Qt::red, Qt::blue }) {
		frame.fill(color);
		draw(frame.rect());
		auto pixels = 0;
		for (auto y = 0; y != size.height(); ++y) {
			for (auto x = 0; x != size.width(); ++x) {
				const auto pixel = layer.pixel(x, y);
				if (qAlpha(pixel)) {
					assert((color == Qt::red) ? !qBlue(pixel) : !qRed(pixel));
					++pixels;
				}
			}
		}
		assert(pixels > 0 && pixels < size.width() * size.height() / 10);
	}
	// Check the direction of refraction across the center of a moving lens.
	for (const auto &bead : rain.beads()) {
		const auto c = bead.body.center().toPoint();
		if (bead.body.width() < 9. || !frame.rect().adjusted(40, 40, -40, -40).contains(c)) {
			continue;
		}
		frame.fill(Qt::red);
		{
			auto p = QPainter(&frame);
			p.fillRect(c.x(), 0, size.width() - c.x(), size.height(), Qt::blue);
		}
		draw(frame.rect());
		assert(qBlue(layer.pixel(c.x() - 3, c.y())) > 0);
		assert(qRed(layer.pixel(c.x() + 2, c.y())) > 0);
		draw({});
		assert(!layer.pixel(c));
		return 0;
	}
	assert(false);
}
