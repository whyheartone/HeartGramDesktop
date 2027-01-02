// Native adaptation of SardineFish/raindrop-fx (see raindrop-fx.LICENSE).
#pragma once

#include <QtCore/QPointF>
#include <QtCore/QSizeF>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace Ui {

class RainGlass final {
public:
	struct Drop {
		QPointF pos;
		QPointF velocity;
		double mass = 0.;
		double friction = 0.;
		double drift = 0.;
		double change = 0.;
		double age = 0.;
		double nextTrail = 0.;
		double trail = 0.;
		int next = -1;

		void absorb(Drop &other) {
			const auto total = mass + other.mass;
			velocity = (velocity * mass + other.velocity * other.mass) / total;
			pos += (other.pos - pos) * (other.mass / total);
			mass = total;
			other.mass = 0.;
		}
	};

	void advance(double now, QSizeF size, int amount, double slope, double spread) {
		if (size.isEmpty()) {
			return;
		}
		const auto initial = _last < 0.;
		const auto dt = std::clamp((now - _last) / 1000., 0., .1);
		if (_last == now && amount == int(_drops.size())) {
			return;
		}
		_last = now;
		_drops.resize(amount);
		const auto regular = amount - amount / 5;
		_cells.fill(-1);
		for (auto i = 0; i != amount; ++i) {
			auto &d = _drops[i];
			if (d.mass < .8 || d.pos.y() < -16. || d.pos.y() > size.height() + 16.
				|| d.pos.x() < -16. || d.pos.x() > size.width() + 16.) {
				d = {};
				if (i >= regular) {
					continue;
				}
				const auto radius = (i % 4) ? 1.15 + random() * 1.7 : 3.5 + random() * 2.8;
				d.mass = radius * radius;
				d.pos = QPointF(random() * size.width(), random() * size.height());
				d.age = (initial || !dt) ? 1. : 0.;
				d.nextTrail = 18. + 20. * random();
			}
			d.age += dt;
			d.change -= dt;
			if (d.change <= 0.) {
				d.friction = 9. + 27. * random();
				d.drift = .09 * slope + spread * .16 * (random() - .5);
				d.change = .15 + random() * .65;
			}
			d.mass -= dt * ((i < regular) ? .34 : 1.8);
			const auto speed = std::clamp(d.velocity.y()
				+ dt * 220. * (1. - d.friction / d.mass), 0., 330.);
			d.velocity = QPointF(speed * d.drift, speed);
			d.pos += d.velocity * dt;
			d.trail = std::min(d.trail + dt * speed, speed * .16);
			d.nextTrail -= dt * speed;
			if (i < regular && d.nextTrail <= 0. && d.mass > 12.) {
				const auto m = d.mass * (.05 + random() * .08);
				// Reuse a vacant slot for a satellite left on the glass.
				for (auto j = regular; j < amount; ++j) {
					auto &child = _drops[j];
					if (child.mass > 0.) {
						continue;
					}
					child = {};
					child.pos = d.pos - QPointF(0., 2. * std::sqrt(d.mass));
					child.mass = m;
					child.nextTrail = 20.;
					d.mass -= m;
					break;
				}
				d.nextTrail = 16. + 22. * random();
			}
			collide(i);
		}
	}

	[[nodiscard]] const auto &drops() const {
		return _drops;
	}

private:
	double random() {
		_seed ^= _seed << 13;
		_seed ^= _seed >> 17;
		_seed ^= _seed << 5;
		return _seed / 4294967296.;
	}

	void collide(int i) {
		auto &d = _drops[i];
		const auto x = int(std::floor(d.pos.x() / 24.));
		const auto y = int(std::floor(d.pos.y() / 24.));
		const auto cell = [&](int a, int b) -> int& {
			return _cells[(unsigned(a) * 31U + unsigned(b) * 127U) % _cells.size()];
		};
		for (auto a = x - 1; a <= x + 1; ++a) {
			for (auto b = y - 1; b <= y + 1; ++b) {
				for (auto j = cell(a, b); j >= 0; j = _drops[j].next) {
					auto &other = _drops[j];
					const auto delta = other.pos - d.pos;
					const auto radius = .9 * (std::sqrt(d.mass) + std::sqrt(other.mass));
					if (QPointF::dotProduct(delta, delta) < radius * radius
						&& d.mass + other.mass <= 121.) {
						other.absorb(d);
						return;
					}
				}
			}
		}
		auto &head = cell(x, y);
		d.next = head;
		head = i;
	}

	std::array<int, 512> _cells;
	std::vector<Drop> _drops;
	quint32 _seed = 0xacc37b51;
	double _last = -1.;
};

} // namespace Ui
