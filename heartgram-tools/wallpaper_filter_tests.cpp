// Standalone Qt Gui test for HeartGram wallpaper filters.
#include "../Telegram/SourceFiles/extera/extera_wallpaper_filter.h"

#include <cassert>
#include <cstdio>

namespace {

void CheckPaletteAndEdges() {
	// Compare the cached levels against the original per-pixel formula,
	// including partial opacity and the last pixels of odd-sized cells.
	auto source = QImage(257, 9, QImage::Format_ARGB32);
	for (auto y = 0; y != source.height(); ++y) {
		for (auto x = 0; x != source.width(); ++x) {
			source.setPixel(x, y, qRgba(x % 256, 255 - x % 256, y, (x + y) % 256));
		}
	}
	for (const auto u : { 1, 2, 8 }) {
		for (const auto id : { 12, 17 }) {
			for (auto strength = 1; strength <= 100; ++strength) {
				const auto result = Extera::WallpaperFilter{ id, strength, u }.apply(source);
				for (auto y = 0; y != source.height(); ++y) {
					for (auto x = 0; x != source.width(); ++x) {
						const auto c = source.pixel(x, y);
						const auto threshold = (id == 17) ? .5f
							: (2 * ((x/u + y/u) % 2) + (y/u) % 2 + .5f) / 4.f;
						const auto map = [&](int v) {
							const auto next = std::min(int(v / 63.75f + threshold) * 63.75f, 255.f);
							return int(v + (next - v) * (strength / 100.f) + .5f);
						};
						assert(result.pixel(x, y) == qPremultiply(qRgba(
							map(qRed(c)), map(qGreen(c)), map(qBlue(c)), qAlpha(c))));
					}
				}
			}
		}
		const auto mosaic = Extera::WallpaperFilter{ 10, 100, u }.apply(source);
		const auto size = u * 5;
		for (auto y = 0; y != source.height(); ++y) {
			for (auto x = 0; x != source.width(); ++x) {
				const auto sample = source.pixel(
					std::min(source.width() - 1, x - x % size + size/2),
					std::min(source.height() - 1, y - y % size + size/2));
				assert(mosaic.pixel(x, y) == qPremultiply(qRgba(
					qRed(sample), qGreen(sample), qBlue(sample), qAlpha(source.pixel(x, y)))));
			}
		}
	}
}

} // namespace

int main() {
	CheckPaletteAndEdges();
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
