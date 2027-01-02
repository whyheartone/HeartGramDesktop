#pragma once

#include "rain_glass.h"
#include <QtCore/QLineF>
#include <QtCore/QSize>
#include <QtCore/QRectF>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace Ui {

// Views in a chat transition share one clock. Integrate changes to the speed
// instead of multiplying the entire elapsed time by the latest setting.
class WallpaperMotion final {
public:
	void advance(qint64 now, qint64 previous, int speed) {
		const auto from = std::max(previous, _tick);
		if (now > from) {
			_elapsed += std::min<qint64>(now - from, 50) * (speed / 100.);
			_tick = now;
		}
	}
	[[nodiscard]] double elapsed() const {
		return _elapsed;
	}
	[[nodiscard]] double distance(int index, double span, double phase, double rate) {
		// Keep temporarily clipped particles when the viewport narrows.
		if (index >= int(_travel.size())) {
			_travel.resize(index + 1);
		}
		return sample(_travel[index], span, phase, rate);
	}
	RainGlass glass;
	static constexpr auto kRainVariants = 8;
	struct Offset {
		double distance;
		double laps;
	};
	[[nodiscard]] Offset rainOffset(int layer, int variant, double span, double rate) {
		auto &drop = _rain[layer][variant];
		return { sample(drop, span, 0., rate), drop.laps };
	}

private:
	struct Travel {
		double position = -1.;
		double sampledAt = 0.;
		double laps = 0.;
	};
	[[nodiscard]] double sample(Travel &t, double span, double phase, double rate) {
		if (t.position < 0.) {
			t.position = span * phase;
		}
		t.position += (_elapsed - t.sampledAt) * rate / 1000.;
		t.sampledAt = _elapsed;
		if (t.position >= span) {
			t.laps += std::floor(t.position / span);
			t.position = std::fmod(t.position, span);
		}
		return t.position;
	}
	std::vector<Travel> _travel;
	std::array<std::array<Travel, kRainVariants>, 3> _rain;
	qint64 _tick = 0;
	double _elapsed = 0.;
};

class WallpaperRain final {
public:
	struct Field {
		QSize size;
		double unit = 1.;
		int density = 100;
		int spread = 80;
		bool compact = false;

		bool operator==(const Field &) const = default;
	};

	static constexpr auto kVariants = WallpaperMotion::kRainVariants;
	static constexpr auto kLayers = 3;

	struct Bead {
		QRectF body;
		QLineF trail;
		double opacity;
		bool operator==(const Bead &) const = default;
	};

	[[nodiscard]] const auto &beads() const {
		return _beads;
	}

	// Neighbours at low spread travel together. Extra density never changes
	// the trajectory of a drop that was already on screen.
	void layout(WallpaperMotion &motion, Field field, double slope, int top) {
		if (_field != field) {
			prepare(field);
		}
		const auto middle = 0.5 * field.size.height();
		const auto t = motion.elapsed() / 1000.;
		layoutGlass(motion, top, slope);
		const auto gust = field.unit * (std::sin(t * .87) + .43 * std::sin(t * 1.91));
		for (auto layer = 0; layer != kLayers; ++layer) {
			auto offsets = std::array<WallpaperMotion::Offset, kVariants>();
			auto tails = std::array<QPointF, kVariants>();
			auto slopes = std::array<double, kVariants>();
			for (auto v = 0; v != kVariants; ++v) {
				const auto rate = (320. + 220. * layer) * (.79 + v * .06);
				offsets[v] = motion.rainOffset(layer, v, _span, rate * field.unit);
				const auto lean = slope + (3.5 - v) * .004 * (1. + std::abs(slope));
				const auto exposure = .022 + .002 * ((v * 5) % 3);
				const auto length = field.unit * rate * exposure / std::sqrt(1. + lean * lean);
				slopes[v] = lean;
				tails[v] = QPointF(length * lean, length);
			}
			auto &lines = _lines[layer];
			for (auto i = 0; i != int(lines.size()); ++i) {
				const auto &seed = _seeds[layer][i];
				const auto offset = offsets[seed.variant];
				const auto distance = offset.distance + seed.y;
				const auto wraps = std::floor(distance / _span);
				const auto y = distance - wraps * _span - _margin;
				const auto lap = offset.laps + wraps;
				const auto x = wrap(seed.x + (y - middle) * slopes[seed.variant]
					+ gust * (2.7 - .65 * layer + seed.variant * .12)
					+ lap * (.381966 * _across), _across) - _margin;
				const auto point = QPointF(x, y + top);
				lines[i] = QLineF(point, point + tails[seed.variant]);
			}
		}
	}

	[[nodiscard]] int variant(int layer, int i) const {
		return _seeds[layer][i].variant;
	}

	[[nodiscard]] const auto &lines() const {
		return _lines;
	}

private:
	struct Seed {
		double x = 0.;
		double y = 0.;
		int variant = 0;
	};

	[[nodiscard]] static double wrap(double value, double period) {
		return value - std::floor(value / period) * period;
	}

	void prepare(Field field) {
		_field = field;
		const auto w = field.size.width();
		const auto h = field.size.height();
		const auto unit = field.unit;
		const auto base = std::clamp(
			std::round(w * double(h) / (12000. * unit * unit)),
			4.,
			field.compact ? 12. : 32.);
		const auto amount = std::max(1, int(std::round(base * field.density / 100.)));
		const auto spread = field.spread * .01;
		_margin = 26. * unit;
		_span = h + 2. * _margin;
		_across = w + 2. * _margin;
		for (auto layer = 0; layer != int(_lines.size()); ++layer) {
			// More distant drops occupy less of the image individually.
			const auto count = amount + (2 - layer) * amount / 2;
			_lines[layer].resize(count);
			_seeds[layer].resize(count);
			for (auto i = 0; i != count; ++i) {
				const auto group = i / 3;
				// Separate placement, size and speed. A single linear seed
				// produces conspicuous repeating diagonal bands.
				const auto noise = [](quint32 value) {
					value ^= value >> 16;
					value *= 0x7feb352dU;
					value ^= value >> 15;
					value *= 0x846ca68bU;
					return value ^ (value >> 16);
				};
				const auto seed = noise(quint32(i + 17 + layer * 151));
				const auto a = (seed >> 16) / 65536. - .5;
				const auto b = (seed & 65535) / 65536. - .5;
				_seeds[layer][i] = {
					_across * (.15 + group * .618034 + layer * .376)
						+ a * (12. * unit + spread * w),
					wrap(_span * (group * .414214 + layer * .72), _span)
						+ b * (18. * unit + spread * h),
					int(noise(group + 103 * layer + 1) % kVariants),
				};
			}
		}
	}

	void layoutGlass(WallpaperMotion &motion, int top, double slope) {
		const auto unit = _field.unit;
		const auto count = int(_seeds.back().size()) * 2;
		motion.glass.advance(motion.elapsed(), QSizeF(_field.size) / unit,
			count, slope, _field.spread / 100.);
		_beads.clear();
		_beads.reserve(count);
		for (const auto &drop : motion.glass.drops()) {
			if (!drop.mass) {
				continue;
			}
			const auto center = drop.pos * unit + QPointF(0., top);
			const auto r = unit * std::sqrt(drop.mass);
			const auto speed = drop.velocity.y();
			const auto h = r * (1. + .65 * std::atan(speed / 170.));
			const auto tail = speed > 0.
				? center - drop.velocity * (drop.trail * unit / speed)
				: center;
			_beads.push_back({
				QRectF(center.x() - r, center.y() - h, 2 * r, 2 * h),
				QLineF(tail, center),
				std::min({ .92, drop.age * 5., drop.mass - .5 }),
			});
		}
	}

	std::vector<Bead> _beads;
	Field _field;
	double _margin = 0.;
	double _span = 0.;
	double _across = 0.;
	std::array<std::vector<Seed>, kLayers> _seeds;
	std::array<std::vector<QLineF>, kLayers> _lines;
};

} // namespace Ui
