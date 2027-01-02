// Refraction for the native Raindrop FX adaptation. See raindrop-fx.LICENSE.
#include "rain_lens.h"
#include "wallpaper_motion.h"

#include <QtGui/QPainter>

namespace Ui {
namespace {

// Pack only the pixels behind the lenses. No screenshot of the chat, full
// wallpaper upload or readback of a window-sized framebuffer.
constexpr auto kSide = 16;
constexpr auto kColumns = 8;
constexpr auto kWidth = kColumns * kSide;
constexpr auto kCapacity = 128;

QRect Tile(int i) {
	return { (i % kColumns) * kSide, (i / kColumns) * kSide, kSide, kSide };
}

void RasterLens(const QImage &tiles, QImage &result, int rows) {
	// Precompute the inverted spherical projection once for all lenses.
	static const auto map = [] {
		auto table = std::array<int, kSide * kSide>();
		for (auto i = 0; i != kSide * kSide; ++i) {
			const auto x = (i % kSide + .5) / 8. - 1.;
			const auto y = (i / kSide + .5) / 8. - 1.;
			const auto r = x * x + y * y;
			const auto lens = 5. + 2.7 * r;
			table[i] = (r < 1.) ? int(8. - x * lens) + kWidth * int(8. - y * lens) : -1;
		}
		return table;
	}();
	for (auto row = 0; row != rows; ++row) {
		const auto src = reinterpret_cast<const QRgb*>(tiles.constScanLine(row * kSide));
		for (auto y = 0; y != kSide; ++y) {
			auto dst = reinterpret_cast<QRgb*>(result.scanLine(row * kSide + y));
			for (auto x = 0; x != kWidth; ++x) {
				const auto index = map[y * kSide + x % kSide];
				dst[x] = (index < 0) ? 0 : src[x - x % kSide + index];
			}
		}
	}
}

} // namespace

void RainLens::paint(QPainter &p, const WallpaperRain &rain, const RainSource &source) {
	if (source.frame.isNull() || source.target.isEmpty() || source.source.isEmpty()) {
		return;
	}
	if (_tiles.isNull() || _result.isNull()) {
		_tiles = QImage(kWidth, kCapacity / kColumns * kSide, QImage::Format_ARGB32_Premultiplied);
		_tiles.fill(Qt::transparent);
		_result = QImage(_tiles.size(), _tiles.format());
	}
	if (_tiles.isNull() || _result.isNull()) {
		return;
	}
	const auto sx = source.source.width() / source.target.width();
	const auto sy = source.source.height() / source.target.height();
	auto active = std::array<const WallpaperRain::Bead*, kCapacity>();
	auto count = 0;
	auto brush = QPainter(&_tiles);
	brush.setRenderHint(QPainter::SmoothPixmapTransform);
	brush.setCompositionMode(QPainter::CompositionMode_Source);
	for (const auto &bead : rain.beads()) {
		if (bead.body.width() < 5. || !source.target.intersects(bead.body)
			|| count == int(active.size())) {
			continue;
		}
		const auto center = bead.body.center() - source.target.topLeft();
		const auto r = 2.5 * bead.body.width();
		auto sample = QRectF(0., 0., 2 * r * sx, 2 * r * sy);
		sample.moveCenter(source.source.topLeft() + QPointF(center.x() * sx, center.y() * sy));
		const auto tile = Tile(count);
		const auto clipped = sample.intersected(source.source).intersected(source.frame.rect());
		if (clipped.isEmpty()) {
			continue;
		}
		brush.drawImage(QRectF(tile), source.frame, clipped);
		active[count++] = &bead;
	}
	if (source.tint.isValid() && count) {
		brush.setCompositionMode(QPainter::CompositionMode_SourceOver);
		brush.fillRect(0, 0, kWidth, Tile(count - 1).bottom() + 1, source.tint);
	}
	brush.end();
	if (!count) {
		return;
	}
	const auto rows = (count + kColumns - 1) / kColumns;
	RasterLens(_tiles, _result, rows);
	const auto opacity = p.opacity();
	for (auto i = 0; i != count; ++i) {
		p.setOpacity(opacity * active[i]->opacity * .8);
		p.drawImage(active[i]->body, _result, QRectF(Tile(i)));
	}
	p.setOpacity(opacity);
}

} // namespace Ui
