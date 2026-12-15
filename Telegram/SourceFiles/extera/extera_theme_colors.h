#pragma once

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>

namespace Extera::ThemeColors {

// Use sRGB bytes, not a mutable palette: preview, export and chat paint must
// agree, including for a seed with the same hue but different lightness.
struct Rgb {
	int r = 0;
	int g = 0;
	int b = 0;
};

struct Monet {
	Rgb seed;
	int mode = 0; // 0: dark, 1: light, 2: AMOLED.
	int brightness = 100;
	int intensity = 60;
};

[[nodiscard]] inline double Luminance(Rgb color) {
	const auto linear = [](int channel) {
		const auto v = channel / 255.;
		return (v <= 0.04045) ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
	};
	return 0.2126 * linear(color.r)
		+ 0.7152 * linear(color.g)
		+ 0.0722 * linear(color.b);
}

[[nodiscard]] inline std::optional<Rgb> Caption(std::string_view name) {
	// Windows DWM and the custom frame both use these palette entries.
	// Keep hover, pressed and close-danger backgrounds distinct.
	if (name == "titleBg" || name == "titleBgActive"
		|| name == "titleButtonBg" || name == "titleButtonBgActive"
		|| name == "titleButtonCloseBg" || name == "titleButtonCloseBgActive") {
		return Rgb{};
	} else if (name == "titleFgActive" || name == "titleButtonFgActive"
			|| name == "titleButtonCloseFgActive") {
		return Rgb{ 230, 230, 230 };
	} else if (name == "titleFg" || name == "titleButtonFg"
			|| name == "titleButtonCloseFg") {
		return Rgb{ 165, 165, 165 };
	}
	return std::nullopt;
}

[[nodiscard]] inline Rgb Tone(
		std::string_view name,
		Rgb original,
		int hue,
		int saturation,
		const Monet &style) {
	const auto oled = (style.mode == 2);
	const auto dark = (style.mode != 1);
	if (oled) {
		if (const auto caption = Caption(name)) {
			return *caption;
		}
	}
	const auto accent = (hue >= 175 && hue <= 255);
	if (!accent && saturation > 45) {
		return original; // Errors, confirmations and multicolour icons.
	}
	const auto lo = std::min({ original.r, original.g, original.b });
	const auto hi = std::max({ original.r, original.g, original.b });
	const auto light = (lo + hi) / 2;
	const auto surface = dark && (light < 76
		|| name == "msgOutBg" || name == "dialogsBgActive");
	if (oled && light <= 34) {
		return {};
	}
	const auto &seed = style.seed;
	const auto min = std::min({ seed.r, seed.g, seed.b });
	const auto max = std::max({ seed.r, seed.g, seed.b });
	const auto mid = (min + max) / 2.;
	const auto intensity = std::clamp(style.intensity, 0, 100) / 100.;
	const auto brightness = std::clamp(style.brightness, 40, 100) / 100.;
	const auto exposure = brightness * (0.65 + 0.7 * mid / 255.);
	const auto strength = intensity * (surface
		? (oled ? 0.32 : 0.48)
		: accent ? (oled ? 0.67 : 0.92) : 0.14);
	// A neutral seed stays neutral. Near-grey seeds must not turn neon.
	const auto tint = [&](int level) {
		const auto amount = strength * std::min(level, 255 - level)
			/ std::max(48., std::min(mid, 255. - mid));
		const auto channel = [&](int source) {
			return std::clamp(int(std::round(level + (source - mid) * amount)), 0, 255);
		};
		return Rgb{ channel(seed.r), channel(seed.g), channel(seed.b) };
	};
	if (surface && oled) {
		// Near-black surfaces, not bright accent fills on a black canvas.
		return tint(std::clamp(int(std::round((light - 20) * 0.55 * exposure)), 5, 42));
	}
	auto target = (!dark && light >= 250) ? 0.965 : Luminance(original);
	if (surface) {
		target *= std::min(1.12, exposure);
	} else if (!dark && light >= 190) {
		target *= 0.69 + 0.31 * std::min(1., exposure);
	} else if (accent && light < 222) {
		// A foreground floor is useful on dark surfaces, but applying it
		// to buttons as well would make the brightness slider ineffective.
		const auto fill = (name.find("Bg") != std::string_view::npos);
		const auto floor = (dark && !fill && light >= 125) ? 0.25 : 0.;
		const auto ceiling = (dark && fill && light < 160) ? 0.175 : 0.97;
		target = std::clamp(
			target * exposure * ((oled && fill) ? 0.84 : 1.),
			std::min(floor, target),
			ceiling);
	}
	auto left = 0;
	auto right = 255;
	while (left < right) {
		const auto center = (left + right) / 2;
		if (Luminance(tint(center)) < target) {
			left = center + 1;
		} else {
			right = center;
		}
	}
	return tint(left);
}

// Constrain the paint colour, not the user's saved choice. Chat text, links,
// replies and voice controls are painted separately from the bubble.
[[nodiscard]] inline Rgb ReadableBubble(Rgb bg, Rgb fg) {
	const auto text = Luminance(fg) + 0.05;
	const auto lightText = (text > 0.225);
	const auto readable = [&](Rgb value) {
		const auto fill = Luminance(value) + 0.05;
		return lightText ? (text >= fill * 4.5) : (fill >= text * 4.5);
	};
	if (readable(bg)) {
		return bg;
	}
	const auto endpoint = lightText ? 0 : 255;
	const auto mix = [&](int t) {
		const auto channel = [&](int c) {
			return (c * (255 - t) + endpoint * t + 127) / 255;
		};
		return Rgb{ channel(bg.r), channel(bg.g), channel(bg.b) };
	};
	auto lo = 0;
	auto hi = 255;
	while (lo < hi) {
		const auto mid = (lo + hi) / 2;
		if (readable(mix(mid))) {
			hi = mid;
		} else {
			lo = mid + 1;
		}
	}
	return mix(lo);
}

[[nodiscard]] inline Rgb Bubble(Rgb color, Rgb foreground, int dim) {
	const auto factor = 100 - std::clamp(dim, 0, 100);
	return ReadableBubble({
		(color.r * factor + 50) / 100,
		(color.g * factor + 50) / 100,
		(color.b * factor + 50) / 100,
	}, foreground);
}

struct Overlay {
	Rgb color;
	int alpha = 0;
};

// Tint, then darken in one source-over pass (0% is exactly transparent).
[[nodiscard]] inline Overlay Wallpaper(Rgb accent, int dim, int tint) {
	dim = std::clamp(dim, 0, 100);
	const auto amount = std::clamp(tint, 0, 40) * (100 - dim);
	const auto opacity = 100 * dim + amount;
	if (!opacity) {
		return {};
	}
	const auto channel = [&](int value) {
		return (value * amount + opacity / 2) / opacity;
	};
	return {
		{ channel(accent.r), channel(accent.g), channel(accent.b) },
		(255 * opacity + 5000) / 10000,
	};
}

} // namespace Extera::ThemeColors
