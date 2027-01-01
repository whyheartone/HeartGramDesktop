// Standalone C++20 regression tests for player timing and hit testing.
#include "../Telegram/SourceFiles/extera/extera_player_motion.h"

#include <initializer_list>
#include <cassert>
#include <cstdio>

namespace {

using namespace Extera::PlayerMotion;

void CheckFrameTiming(double damping, double stiffness, double epsilon) {
	auto direct = Spring();
	direct.setup(damping, stiffness, epsilon);
	direct.to(1.);
	direct.step(100);
	for (const auto hz : { 60, 75, 90, 120, 144, 165, 240 }) {
		auto spring = Spring();
		spring.setup(damping, stiffness, epsilon);
		spring.to(1.);
		auto elapsed = 0;
		for (auto frame = 1; elapsed < 100; ++frame) {
			const auto time = std::min(100, (1000 * frame + hz / 2) / hz);
			spring.step(time - elapsed);
			elapsed = time;
		}
		assert(std::abs(spring.value - direct.value) < 1.e-10);
		assert(std::abs(spring.velocity - direct.velocity) < 1.e-10);
		// Interrupt, reverse and let the spring settle on its new target.
		spring.to(-1.);
		for (auto frame = 0; frame < 3 * hz; ++frame) {
			spring.step(1000 / hz);
		}
		assert(!spring.running && spring.value == -1. && !spring.velocity);
		spring.to(1.);
		spring.jump(0.);
		spring.step(7);
		assert(!spring.running && !spring.value && !spring.velocity);
	}
}

void CheckRewind() {
	for (const auto direction : { -1, 1 }) {
		auto position = 60000;
		for (auto ms = 0; ms <= 6100; ++ms) {
			const auto progress = RewindProgress(direction, 60000, ms, 120000);
			assert(std::abs(progress * 120000 - position) < 1.e-7);
			const auto back = (ms < 2000) ? 3 : (ms < 4000) ? 6 : 12;
			position += direction * (back + (direction > 0 ? 1 : 0));
		}
	}
	assert(RewindProgress(1, 100, 0, 0) == 0.);
	assert(RewindProgress(1, 100, -1, 1000) == 0.1);
	assert(RewindProgress(-1, 100, 6000, 1000) == 0.);
	assert(RewindProgress(1, 100, 6000, 1000) == 1.);
	for (const auto target : { 0., 1. }) {
		const auto start = 1. - target;
		const auto value = Approach(start, target, 0.19, 0.04, 0.22);
		const auto split = Approach(start, target, 0.13, 0.04, 0.22);
		assert(std::abs(Approach(split, target, 0.06, 0.04, 0.22) - value) < 1.e-10);
	}
}

void CheckSlidingRows() {
	for (const auto ratio : { 1., 1.25, 1.5, 2. }) {
		for (auto i = 0; i <= 100; ++i) {
			const auto alpha = i / 100.;
			const auto raw = 16. * (1. - alpha);
			assert(PanelOffset(alpha, 16., 0.) == raw);
			const auto shift = PanelOffset(alpha, 16., ratio);
			assert(std::abs(shift - raw) <= 0.5 / ratio + 1.e-9);
			const auto origin = std::round((122. - 19.25) * ratio) / ratio + shift;
			// A click on a moving row should select what was painted.
			const auto hitOrigin = Snap(122. - 19.25, ratio) + shift;
			for (auto row = 0; row != 14; ++row) {
				const auto top = origin + row * 56;
				for (const auto y : { top + 2., top + 28., top + 54. }) {
					assert(QueueRowAt(int(y), hitOrigin, 56) == row);
				}
			}
		}
	}
	assert(QueueRowAt(99, 100., 56) == -1);
	assert(QueueRowAt(100, 100., 56) == 0);
	assert(QueueRowAt(156, 100., 56) == 1);
	assert(PanelOffset(-0.02, 16., 1.25) == 16.);
	assert(PanelOffset(1.02, 16., 1.25) == 0.);
}

} // namespace

int main() {
	CheckFrameTiming(0.6, 800., 0.002);
	CheckFrameTiming(1., 1600., 0.002);
	CheckFrameTiming(1., 220., 0.0005);
	CheckFrameTiming(1., 125., 0.05);
	CheckRewind();
	CheckSlidingRows();
	std::puts("Player motion and queue hit testing passed.");
}
