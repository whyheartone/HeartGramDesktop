// Standalone Qt Gui test for HeartGram wallpaper filters.
#include "../Telegram/SourceFiles/extera/extera_wallpaper_filter.h"

#include <cassert>
#include <cstdio>

int main() {
	using Extera::WallpaperFilter;
	auto image = QImage(67, 41, QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(2.);
	for (auto y = 0; y != image.height(); ++y) {
		for (auto x = 0; x != image.width(); ++x) {
			image.setPixel(x, y, qPremultiply(qRgba(
				(x * 13) % 256, (y * 17) % 256, (x * y) % 256, x ? 255 : 0)));
		}
	}
	const auto copy = image.copy();
	for (auto id = 0; id <= 17; ++id) {
		const auto off = WallpaperFilter{ id, 0 }.apply(image);
		assert(off.cacheKey() == image.cacheKey());
		for (auto scale : { 1, 2, 3 }) {
			const auto full = WallpaperFilter{ id, 100, scale }.apply(image);
			const auto half = WallpaperFilter{ id, 50, scale }.apply(image);
			assert(full.size() == image.size() && full.devicePixelRatio() == 2.);
			assert((id == 0) == (full == image));
			assert((id == 0) == (half == image));
			for (auto y = 0; y != image.height(); ++y) {
				assert(!full.pixel(0, y));
				for (auto x = 1; x != image.width(); ++x) {
					const auto pixel = full.pixel(x, y);
					assert(qAlpha(pixel) == 255);
					if (id == 1) {
						assert(qRed(pixel) == qBlue(pixel) && qRed(pixel) == qGreen(pixel));
					}
					if (id == 15) {
						assert(qGreen(pixel) == qGreen(image.pixel(x, y)));
					}
				}
			}
		}
	}
	assert((WallpaperFilter{ 98, 100 }.apply(image) == image));
	assert((WallpaperFilter{ 14, 100 }.apply(QImage()).isNull()));
	assert(copy == image);
	std::puts("Wallpaper filters: original, 17 styles, 3 scales, alpha and strength OK.");
}
