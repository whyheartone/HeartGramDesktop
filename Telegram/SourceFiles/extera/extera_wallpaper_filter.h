#pragma once

#include <QtGui/QImage>

#include <algorithm>
#include <cmath>

namespace Extera {

// IDs, colour matrices, glyphs and shader formulae follow HeartGram Android's
// WallpaperVideoEffects. This version operates on cached, premultiplied images.
struct WallpaperFilter {
	int id = 0;
	int strength = 100;
	int unit = 1;

	bool operator==(const WallpaperFilter &) const = default;
	explicit operator bool() const {
		return id > 0 && id <= 17 && strength > 0;
	}

	[[nodiscard]] QImage apply(QImage source) const {
		if (!*this || source.isNull()) {
			return source;
		}
		static constexpr float kColors[][12] = {
			{ 1,0,0,0, 0,1,0,0, 0,0,1,0 },
			{ .213f,.715f,.072f,0, .213f,.715f,.072f,0, .213f,.715f,.072f,0 },
			{ 1.09f,.09f,0,7, 0,.92f,.04f,1, .06f,0,.79f,6 },
			{ .79f,.06f,0,1, 0,.96f,.06f,5, 0,.12f,1.04f,9 },
			{ .86f,.08f,0,14, .02f,.84f,.06f,12, .05f,.04f,.73f,23 },
			{ .393f,.769f,.189f,0, .349f,.686f,.168f,0, .272f,.534f,.131f,0 },
			{ .18f,.61f,.06f,33, .13f,.46f,.05f,14, .13f,.45f,.05f,75 },
			{ .09f,.28f,.03f,5, .15f,.52f,.05f,12, .19f,.63f,.06f,36 },
		};
		const auto w = source.width();
		const auto h = source.height();
		const auto u = std::clamp(unit, 1, 8);
		const auto amount = std::min(strength, 100) / 100.f;
		const auto input = std::move(source).convertToFormat(QImage::Format_ARGB32);
		auto out = QImage(w, h, QImage::Format_ARGB32_Premultiplied);
		if (input.isNull() || out.isNull()) {
			return {};
		}
		out.setDevicePixelRatio(input.devicePixelRatio());
		const auto sample = [&](int x, int y) {
			const auto row = input.constScanLine(std::clamp(y, 0, h - 1));
			return reinterpret_cast<const QRgb*>(row)[std::clamp(x, 0, w - 1)];
		};
		const auto luma = [](QRgb pixel) {
			return (0.2126f * qRed(pixel) + 0.7152f * qGreen(pixel)
				+ 0.0722f * qBlue(pixel)) / 255.f;
		};
		for (auto y = 0; y < h; ++y) {
			const auto row = reinterpret_cast<const QRgb*>(input.constScanLine(y));
			const auto dest = reinterpret_cast<QRgb*>(out.scanLine(y));
			const auto scan = (id == 13) ? 0.86f + 0.14f * std::cos(3.14159265f * y / u) : 1.f;
			for (auto x = 0; x < w; ++x) {
				const auto pixel = row[x];
				const auto r = float(qRed(pixel));
				const auto g = float(qGreen(pixel));
				const auto b = float(qBlue(pixel));
				const auto blend = [&](float base, float next) {
					const auto value = (id < 8) ? next : std::clamp(next, 0.f, 255.f);
					return std::clamp(int(base + (value - base) * amount + .5f), 0, 255);
				};
				const auto put = [&](float red, float green, float blue) {
					dest[x] = qPremultiply(qRgba(blend(r, red), blend(g, green),
						blend(b, blue), qAlpha(pixel)));
				};
				if (id < 8) {
					const auto transform = [&](int i) {
						const auto m = kColors[id] + i;
						return r * m[0] + g * m[1] + b * m[2] + m[3];
					};
					put(transform(0), transform(4), transform(8));
				} else if (id == 8 || id == 9) {
					const auto c = sample(x / (5*u) * (5*u) + 5*u/2, y / (7*u) * (7*u) + 7*u/2);
					const auto light = std::sqrt(luma(c));
					const auto bits = (light < .10f) ? 0 : (light < .22f) ? 131072
						: (light < .33f) ? 8224 : (light < .43f) ? 1792
						: (light < .52f) ? 10016 : (light < .63f) ? 28784
						: (light < .75f) ? 337701 : (light < .88f) ? 719610 : 974230;
					const auto tx = (x / u) % 5;
					const auto ty = (y / u) % 7;
					const auto ink = tx < 4 && ty < 5 && (bits & (1 << (tx + 4 * ty)));
					if (id == 8) {
						const auto glyph = [&](int v) { return v * .08f + (ink ? 61.2f + v * 1.35f : 0.f); };
						put(glyph(qRed(c)), glyph(qGreen(c)), glyph(qBlue(c)));
					} else {
						const auto k = ink ? 255.f * (.35f + light) : 0.f;
						put(2.55f + .25f*k, 11.475f + k, 7.65f + .54f*k);
					}
				} else if (id == 10 || id == 11) {
					const auto size = u * ((id == 10) ? 5 : 4);
					const auto c = sample(x - x % size + size/2, y - y % size + size/2);
					if (id == 10) {
						put(qRed(c), qGreen(c), qBlue(c));
					} else {
						const auto radius = .1f + .54f * std::sqrt(luma(c));
						const auto dx = (x % size + .5f) / size - .5f;
						const auto dy = (y % size + .5f) / size - .5f;
						const auto k = std::clamp((radius + .045f - std::sqrt(dx*dx + dy*dy)) / .09f, 0.f, 1.f);
						const auto dot = 1.5f * k*k * (3.f - 2.f*k);
						put(6.375f + dot*qRed(c), 6.375f + dot*qGreen(c), 6.375f + dot*qBlue(c));
					}
				} else if (id == 12 || id == 17) {
					const auto threshold = (id == 17) ? .5f
						: (2 * ((x/u + y/u) % 2) + (y/u) % 2 + .5f) / 4.f;
					const auto levels = [&](float v) { return int(v / 63.75f + threshold) * 63.75f; };
					put(levels(r), levels(g), levels(b));
				} else if (id == 13) {
					const auto crt = [&](float v) { return (v * 1.16f - 5.1f) * scan; };
					put(crt(r)*.93f, crt(g)*1.07f, crt(b)*1.03f);
				} else if (id == 15) {
					const auto d = int(2.4f*u + .5f);
					put(qRed(sample(x-d, y)), g, qBlue(sample(x+d, y)));
				} else {
					const auto lum = luma(pixel);
					const auto dx = luma(sample(x+u, y)) - lum;
					const auto dy = luma(sample(x, y+u)) - lum;
					const auto edge = std::min(1.f, 5.f * std::sqrt(dx*dx + dy*dy));
					if (id == 14) {
						put(r*.25f + edge*(48.45f + r*.81f), g*.25f + edge*(216.75f - r*.65f),
							b*.25f + edge*(255.f - r*.4f));
					} else {
						const auto k = 255.f * (.5f + lum * .6f) * (1.f - edge);
						put(.95f*k, .9f*k, .78f*k);
					}
				}
			}
		}
		return out;
	}
};

} // namespace Extera
