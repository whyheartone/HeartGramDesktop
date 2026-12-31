#pragma once

#include <QtCore/QLineF>
#include <QtCore/QSize>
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
	[[nodiscard]] double rainDistance(int layer, double span, double unit) {
		return sample(_rain[layer], span, 0., unit * (240 + layer * 125));
	}

private:
	struct Travel {
		double position = -1.;
		double sampledAt = 0.;
	};
	[[nodiscard]] double sample(Travel &t, double span, double phase, double rate) {
		if (t.position < 0.) {
			t.position = span * phase;
		}
		t.position += (_elapsed - t.sampledAt) * rate / 1000.;
		t.sampledAt = _elapsed;
		if (t.position >= span) {
			t.position = std::fmod(t.position, span);
		}
		return t.position;
	}
	std::vector<Travel> _travel;
	std::array<Travel, 3> _rain;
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

	// Only the three layer offsets and the projection change each frame.
	// Keep drops in triples, like SeasonalParticles.Rain on Android.
	void layout(WallpaperMotion &motion, Field field, double slope, int top) {
		if (_field != field) {
			prepare(field);
		}
		const auto middle = 0.5 * field.size.height();
		for (auto layer = 0; layer != int(_lines.size()); ++layer) {
			const auto offset = motion.rainDistance(layer, _span, field.unit);
			auto &lines = _lines[layer];
			for (auto i = 0; i != int(lines.size()); ++i) {
				const auto &seed = _seeds[layer][i];
				auto y = offset + seed.y;
				if (y >= _span) {
					y -= _span;
				}
				y -= _margin;
				const auto x = wrap(seed.x + (y - middle) * slope, _across) - _margin;
				y += top;
				lines[i] = QLineF(x, y, x + slope * seed.length, y + seed.length);
			}
		}
	}

	[[nodiscard]] const auto &lines() const {
		return _lines;
	}

private:
	struct Seed {
		double x = 0.;
		double y = 0.;
		double length = 0.;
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
		const auto count = std::max(1, int(std::round(base * field.density / 100.)));
		const auto spread = field.spread * .01;
		_margin = 26. * unit;
		_span = h + 2. * _margin;
		_across = w + 2. * _margin;
		for (auto layer = 0; layer != int(_lines.size()); ++layer) {
			_lines[layer].resize(count);
			_seeds[layer].resize(count);
			for (auto i = 0; i != count; ++i) {
				const auto group = i / 3;
				const auto seed = quint32(i + 17 + layer * 79) * 0x9e3779b1U;
				const auto a = (seed >> 16) / 65536. - .5;
				const auto b = (seed & 65535) / 65536. - .5;
				_seeds[layer][i] = {
					_across * (.15 + group * .618034 + layer * .376)
						+ a * (12. * unit + spread * w),
					wrap(_span * (group * .414214 + layer * .72)
						+ b * (18. * unit + spread * h), _span),
					unit * (7. + layer * 3. + b * 3.),
				};
			}
		}
	}

	Field _field;
	double _margin = 0.;
	double _span = 0.;
	double _across = 0.;
	std::array<std::vector<Seed>, 3> _seeds;
	std::array<std::vector<QLineF>, 3> _lines;
};

} // namespace Ui
