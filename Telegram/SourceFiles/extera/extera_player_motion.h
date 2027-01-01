#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Extera::PlayerMotion {

[[nodiscard]] constexpr double Lerp(double a, double b, double t) {
	return a + (b - a) * t;
}

[[nodiscard]] constexpr double Clamp01(double value) {
	return std::clamp(value, 0., 1.);
}

[[nodiscard]] constexpr double Smooth(double value) {
	const auto t = Clamp01(value);
	return t * t * (3. - 2. * t);
}

[[nodiscard]] inline double Approach(
		double current,
		double target,
		double dt,
		double up,
		double down) {
	const auto tau = (target > current) ? up : down;
	return current + (target - current) * (1. - std::exp(-dt / tau));
}

// Integrate each part of the hold separately, even if a frame crosses
// the two- or four-second mark. Speeds are 3/6/12x back and 4/7/13x forward.
[[nodiscard]] inline double RewindProgress(
		int direction,
		std::int64_t start,
		std::int64_t elapsed,
		std::int64_t duration) {
	if (duration <= 0) {
		return 0.;
	}
	const auto t = std::max(0., double(elapsed));
	const auto distance = t * ((direction < 0) ? 3. : 4.)
		+ 3. * std::max(0., t - 2000.)
		+ 6. * std::max(0., t - 4000.);
	return Clamp01((start + direction * distance) / duration);
}

// Shift queue rows by whole physical pixels. Lyrics retain their subpixel
// motion. Painting and pointer input must use the same origin throughout.
[[nodiscard]] inline double Snap(double value, double ratio) {
	return (ratio > 0.) ? std::round(value * ratio) / ratio : value;
}

[[nodiscard]] inline double PanelOffset(
		double alpha,
		double travel,
		double ratio) {
	return Snap((1. - Clamp01(alpha)) * travel, ratio);
}

[[nodiscard]] inline int QueueRowAt(int y, double origin, int rowHeight) {
	return int(std::floor((y + 0.5 - origin) / rowHeight));
}

// Material3Tokens.createSpring: a damped spring with unit mass.
struct Spring {
	double value = 0.;
	double velocity = 0.;
	double target = 0.;
	double damping = 1.;
	double stiffness = 800.;
	double epsilon = 0.001;
	bool running = false;

	void setup(double dampingRatio, double stiff, double eps) {
		damping = dampingRatio;
		stiffness = stiff;
		epsilon = eps;
	}
	void to(double next) {
		if (target != next || !running) {
			target = next;
			running = (std::abs(value - target) > epsilon)
				|| (std::abs(velocity) > epsilon);
		}
	}
	void jump(double next) {
		value = target = next;
		velocity = 0.;
		running = false;
	}
	void step(std::int64_t elapsed) {
		if (!running || elapsed <= 0) {
			return;
		}
		// The shared ticker reports whole milliseconds. Use a fixed integration
		// step so a 7 + 7 + 6 ms sequence follows the same spring as 10 + 10.
		constexpr auto h = 0.001;
		const auto c = 2. * damping * std::sqrt(stiffness);
		for (auto i = 0; i < elapsed; ++i) {
			const auto a = -stiffness * (value - target) - c * velocity;
			velocity += a * h;
			value += velocity * h;
		}
		if (std::abs(value - target) < epsilon
			&& std::abs(velocity) < epsilon * 10.) {
			value = target;
			velocity = 0.;
			running = false;
		}
	}
};

} // namespace Extera::PlayerMotion
