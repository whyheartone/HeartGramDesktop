// Standalone Qt Core test: c++ -std=c++20 seasonal_motion_tests.cpp $(pkg-config --cflags --libs Qt6Core)
#include "../Telegram/SourceFiles/extera/extera_seasonal.h"
#include "../Telegram/SourceFiles/ui/effects/wallpaper_motion.h"

#include <cassert>
#include <cstdio>

namespace {

using namespace Extera::Seasonal;
using namespace Qt::StringLiterals;

void CheckSettings() {
	constexpr auto month = std::array{ 1, 1, 2, 2, 2, 4, 4, 4, 3, 3, 3, 1 };
	for (auto i = 0; i != 12; ++i) {
		assert(Season(i + 1) == month[i]);
	}
	for (auto i = 0; i <= 6; ++i) {
		assert(Effect(i, false) == i);
		assert(Effect(i + (i >= 4), true) == i);
	}
	assert(Effect(4, true, true) == 1 && Effect(4, true, false) == 0);
	assert(Effect(7, false) == 0 && Effect(8, true) == 0 && Effect(-1, false) == 0);
	const auto profiles = Read(QJsonObject{
		{ u"wallpaper_rain_angle"_s, -92 },
		{ u"wallpaper_rain_speed"_s, 203 },
		{ u"wallpaper_rain_density"_s, 1 },
		{ u"wallpaper_rain_spread"_s, -5 },
		{ u"wallpaper_rain_dialogs_density"_s, 71 },
		{ u"wallpaper_snow_density"_s, 166 },
		{ u"wallpaper_snow_dialogs_density"_s, -1 },
	}, false);
	const auto &rain = profiles[kRain];
	assert(rain.angle == -60 && rain.speed == 200 && rain.spread == 0);
	assert(rain.amount(false) == 25 && rain.amount(true) == 71);
	assert(profiles[1].amount(true) == 166);
	assert(profiles[2] == Default(2));
	assert(Default(kRain).angle == 10 && Default(kRain).spread == 80);
}

void CheckMotion() {
	auto clock = Ui::WallpaperMotion();
	auto oldChat = Ui::WallpaperRain();
	auto newChat = Ui::WallpaperRain();
	auto field = Ui::WallpaperRain::Field{ QSize(1280, 960) };
	const auto slope = std::tan(10. * std::acos(-1.) / 180.);
	const auto point = [&] { return oldChat.lines()[0][0].p1(); };
	oldChat.layout(clock, field, slope, -72);
	const auto initial = point();
	const auto buffer = oldChat.lines()[0].data();
	for (auto frame = 1; frame <= 20; ++frame) {
		clock.advance(frame * 7, (frame - 1) * 7, 100);
		oldChat.layout(clock, field, slope, -72);
		clock.advance(frame * 7, (frame - 1) * 7, 100);
		newChat.layout(clock, field, slope, -72);
		assert(newChat.lines() == oldChat.lines());
		assert(newChat.beads() == oldChat.beads());
		assert(clock.elapsed() == frame * 7);
		assert(oldChat.lines()[0].data() == buffer);
	}
	const auto travel = point().y() - initial.y();
	assert(travel > 30. && travel < 60.);
	const auto &nearby = oldChat.lines().back();
	assert(nearby.front().length() > oldChat.lines().front().front().length());
	// No rows of identical streaks travelling in lockstep across the frame.
	auto variants = std::array<bool, Ui::WallpaperRain::kVariants>();
	for (auto i = 0; i != int(nearby.size()); ++i) {
		variants[oldChat.variant(2, i)] = true;
	}
	assert(std::count(variants.begin(), variants.end(), true) >= 4);
	const auto before = point();
	// Move the viewport by the exact height of the music bar.
	oldChat.layout(clock, field, slope, -108);
	assert(std::abs(point().y() - before.y() + 36.) < 1e-8);
	assert(point().x() == before.x());
	clock.advance(147, 140, 200);
	oldChat.layout(clock, field, slope, -72);
	assert(std::abs(point().y() - before.y() - travel * .1) < 1e-8);
	const auto stable = point();
	field.density = 200;
	oldChat.layout(clock, field, slope, -72);
	assert(point() == stable && oldChat.lines()[0].size() == 128 && oldChat.lines()[2].size() == 64);
	field.compact = true;
	oldChat.layout(clock, field, slope, -72);
	assert(point() == stable && oldChat.lines()[0].size() == 48 && oldChat.lines()[2].size() == 24);
	clock.advance(50000, 147, 100);
	assert(clock.elapsed() == 204.); // Resume without a multi-second jump.
	const auto snow = clock.distance(0, 440., .5, 50.);
	assert(std::abs(snow - 230.2) < 1e-8);
	assert(clock.distance(0, 640., .5, 50.) == snow);
}

void CheckGlass() {
	using Drop = Ui::RainGlass::Drop;
	auto a = Drop{ QPointF(0., 0.), QPointF(4., 8.), 9. };
	auto b = Drop{ QPointF(2., 4.), QPointF(0., 4.), 3. };
	a.absorb(b);
	assert(a.mass == 12. && !b.mass && a.velocity == QPointF(3., 7.));
	assert(a.pos == QPointF(.5, 1.));
	auto glass = Ui::RainGlass();
	auto trail = false;
	auto merged = false;
	auto still = false;
	for (auto tick = 0; tick <= 600; ++tick) {
		glass.advance(tick * 16., QSizeF(480, 360), 80, .2, .8);
		for (const auto &drop : glass.drops()) {
			assert(drop.mass >= 0. && drop.mass <= 121.);
			trail |= drop.trail > 5.;
			merged |= drop.mass > 40.;
			still |= drop.age > 1. && !drop.velocity.y();
		}
	}
	assert(merged && trail && still);
}

void CheckBounds() {
	auto clock = Ui::WallpaperMotion();
	auto rain = Ui::WallpaperRain();
	auto frame = 0;
	for (const auto size : { QSize(0, 0), QSize(1, 1), QSize(338, 90), QSize(3840, 2160) }) {
		for (const auto unit : { 1., 1.25, 2. }) {
			for (const auto density : { 25, 100, 200 }) {
				for (const auto spread : { 0, 80, 100 }) {
					for (const auto slope : { -std::sqrt(3.), 0., std::sqrt(3.) }) {
						const auto field = Ui::WallpaperRain::Field{ size, unit, density, spread };
						for (auto tick = 0; tick != 30; ++tick) {
							++frame;
							clock.advance(frame * 19, (frame - 1) * 19, 200);
							rain.layout(clock, field, slope, 0);
							const auto pad = unit * 26.;
							assert(rain.beads().size() <= 128);
							for (const auto &bead : rain.beads()) {
								assert(bead.opacity >= 0. && bead.opacity <= 1.);
								assert(bead.body.isValid() && bead.trail.length() <= 56. * unit);
							}
							for (const auto &lines : rain.lines()) {
								assert(!lines.empty() && lines.size() <= 128);
								for (const auto &line : lines) {
									assert(line.dy() > 0. && line.dy() < pad);
									assert(std::abs(line.dx() / line.dy() - slope) < .04);
									assert(line.length() < pad);
									assert(line.x1() >= -pad && line.x1() < size.width() + pad);
									assert(line.y1() >= -pad && line.y1() < size.height() + pad);
								}
							}
						}
					}
				}
			}
		}
	}
	std::printf("Passed %d rain frames.\n", frame);
}

} // namespace

int main() {
	CheckSettings();
	CheckMotion();
	CheckGlass();
	CheckBounds();
	std::puts("Seasons, motion, density, bounds and shared chat timeline passed.");
}
