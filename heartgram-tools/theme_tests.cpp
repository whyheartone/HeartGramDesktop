// Standalone, no Qt required: c++ -std=c++17 theme_tests.cpp -o theme_tests
#include "../Telegram/SourceFiles/extera/extera_theme_colors.h"

#include <cassert>
#include <cstdio>

namespace {

using namespace Extera::ThemeColors;

[[nodiscard]] bool Equal(Rgb a, Rgb b) {
	return a.r == b.r && a.g == b.g && a.b == b.b;
}

[[nodiscard]] bool Valid(Rgb c) {
	return std::min({ c.r, c.g, c.b }) >= 0
		&& std::max({ c.r, c.g, c.b }) <= 255;
}

[[nodiscard]] double Contrast(Rgb a, Rgb b) {
	const auto l1 = Luminance(a) + 0.05;
	const auto l2 = Luminance(b) + 0.05;
	return std::max(l1, l2) / std::min(l1, l2);
}

void TestCaptions() {
	const auto oled = Monet{ { 0, 255, 0 }, 2 };
	for (const auto name : { "titleBg", "titleBgActive", "titleButtonBg",
			"titleButtonBgActive", "titleButtonCloseBg", "titleButtonCloseBgActive" }) {
		assert(Equal(Tone(name, { 48, 48, 48 }, -1, 0, oled), {}));
	}
	for (const auto name : { "titleFg", "titleFgActive", "titleButtonFg",
			"titleButtonFgActive", "titleButtonCloseFg", "titleButtonCloseFgActive" }) {
		assert(Contrast(Tone(name, { 48, 48, 48 }, -1, 0, oled), {}) > 4.5);
	}
	const auto danger = Rgb{ 230, 10, 52 };
	assert(!Caption("titleButtonCloseBgOver"));
	assert(Equal(Tone("titleButtonCloseBgOver", danger, 348, 235, oled), danger));
	for (const auto mode : { 0, 1 }) {
		const auto normal = Monet{ { 0, 255, 0 }, mode };
		assert(!Equal(Tone("titleBg", { 48, 48, 48 }, -1, 0, normal), {}));
	}
}

void TestTints() {
	const auto outgoing = [](Monet m) {
		return Tone("msgOutBg", { 43, 82, 120 }, 210, 120, m);
	};
	const auto green = Monet{ { 0, 255, 0 }, 2 };
	const auto subtle = outgoing(green);
	assert(subtle.g > subtle.r && subtle.r == subtle.b);
	assert(subtle.g < 48 && subtle.g - subtle.r <= 16);
	assert(Equal(Tone("windowBg", { 24, 34, 44 }, 210, 75, green), {}));
	assert(Luminance(outgoing({ green.seed, 2, 45 })) < Luminance(subtle));
	assert(Luminance(outgoing({ { 0, 84, 0 }, 2 })) < Luminance(subtle));
	const auto button = [](Monet m) {
		return Tone("windowBgActive", { 82, 136, 193 }, 211, 121, m);
	};
	assert(Luminance(button({ green.seed, 2, 40 }))
		< Luminance(button({ green.seed, 2, 70 })));
	assert(Luminance(button({ green.seed, 2, 70 })) < Luminance(button(green)));
	assert(Contrast(button(green), { 255, 255, 255 }) >= 4.5);
	assert(Equal(outgoing({ green.seed, 2, -10, 145 }), outgoing({ green.seed, 2, 40, 100 })));
	for (const auto neutral : { outgoing({ green.seed, 2, 100, 0 }),
			outgoing({ { 127, 127, 127 }, 2 }) }) {
		assert(neutral.r == neutral.g && neutral.g == neutral.b);
	}
	for (const auto mode : { 0, 1, 2 }) {
		for (const auto seed : { Rgb{}, Rgb{ 255, 255, 255 }, Rgb{ 15, 127, 245 },
				Rgb{ 239, 18, 83 }, Rgb{ 34, 35, 36 }, Rgb{ 0, 255, 0 } }) {
			for (auto intensity = 0; intensity <= 100; intensity += 10) {
				for (auto brightness = 40; brightness <= 100; brightness += 10) {
					const auto m = Monet{ seed, mode, brightness, intensity };
					assert(Valid(outgoing(m)));
					assert(Valid(Tone("windowBg", { 252, 252, 252 }, -1, 0, m)));
					assert(Valid(Tone("linkFg", { 92, 161, 220 }, 208, 164, m)));
				}
			}
		}
	}
}

void TestBubbles() {
	for (const auto bg : { Rgb{}, Rgb{ 255, 255, 255 }, Rgb{ 0, 255, 128 },
			Rgb{ 28, 38, 48 }, Rgb{ 88, 122, 56 }, Rgb{ 245, 0, 45 } }) {
		for (const auto fg : { Rgb{}, Rgb{ 255, 255, 255 }, Rgb{ 117, 117, 117 },
				Rgb{ 115, 115, 115 }, Rgb{ 28, 38, 48 }, Rgb{ 227, 236, 249 } }) {
			for (auto dim = 0; dim <= 100; ++dim) {
				const auto output = Bubble(bg, fg, dim);
				assert(Valid(output));
				assert(Contrast(output, fg) >= 4.5);
			}
		}
	}
	assert(Equal(Bubble({ 12, 72, 32 }, { 255, 255, 255 }, 0), { 12, 72, 32 }));
}

void TestWallpaper() {
	const auto accent = Rgb{ 15, 175, 140 };
	assert(Wallpaper(accent, 0, 0).alpha == 0);
	assert(Wallpaper(accent, -1, -8).alpha == 0);
	assert(Wallpaper(accent, 0, 100).alpha == 102);
	for (auto tint = 0; tint <= 40; ++tint) {
		auto previous = -1;
		for (auto dim = 0; dim <= 100; ++dim) {
			const auto o = Wallpaper(accent, dim, tint);
			assert(o.alpha >= previous && o.alpha <= 255 && Valid(o.color));
			previous = o.alpha;
			for (const auto value : { 0, 127, 255 }) {
				const auto expected = (value * (100 - tint) + accent.g * tint)
					* (100 - dim) / 10000.;
				const auto actual = (o.color.g * o.alpha + value * (255 - o.alpha)) / 255.;
				assert(std::abs(actual - expected) <= 1.);
			}
		}
		assert(previous == 255);
	}
}

} // namespace

int main() {
	TestCaptions();
	TestTints();
	TestBubbles();
	TestWallpaper();
	std::puts("Theme colours: captions, Monet, bubbles and wallpaper passed.");
}
