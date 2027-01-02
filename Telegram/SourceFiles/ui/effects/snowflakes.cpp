/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ui/effects/snowflakes.h"

#include "base/random.h"
#include "ui/effects/animation_value_f.h"
#include "ui/painter.h"
#include "ui/power_saving.h"

#include <QtGui/QPainterPath>
#include <QtWidgets/QWidget>
#include <array>
#include <cmath>

#include <QtCore/QDateTime>
#include <QtCore/QtMath>

namespace Ui {
namespace {

[[nodiscard]] QImage PrepareSnowflake(QBrush brush, bool contrast = false) {
	constexpr auto kPenWidth = 1.;
	constexpr auto kTailCount = 6;
	constexpr auto kAngle = (-M_PI / 2.);
	constexpr auto kTailSize = 6.;
	constexpr auto kSubtailPositionRatio = 2 / 3.;
	constexpr auto kSubtailSize = kTailSize / 3;
	constexpr auto kSubtailAngle1 = -M_PI / 6.;
	constexpr auto kSubtailAngle2 = -M_PI - kSubtailAngle1;
	constexpr auto kSpriteSize = (kTailSize + kPenWidth / 2.) * 2;

	const auto x = float64(style::ConvertScaleExact(kSpriteSize / 2.));
	const auto y = float64(style::ConvertScaleExact(kSpriteSize / 2.));
	const auto tailSize = style::ConvertScaleExact(kTailSize);
	const auto subtailSize = style::ConvertScaleExact(kSubtailSize);
	const auto endTail = QPointF(
		std::cos(kAngle) * tailSize,
		std::sin(kAngle) * tailSize);
	const auto startSubtail = endTail * kSubtailPositionRatio;
	const auto endSubtail1 = startSubtail + QPointF(
		subtailSize * std::cos(kSubtailAngle1),
		subtailSize * std::sin(kSubtailAngle1));
	const auto endSubtail2 = startSubtail + QPointF(
		subtailSize * std::cos(kSubtailAngle2),
		subtailSize * std::sin(kSubtailAngle2));

	const auto pen = QPen(
		std::move(brush),
		style::ConvertScaleExact(kPenWidth),
		Qt::SolidLine,
		Qt::RoundCap,
		Qt::RoundJoin);

	const auto s = style::ConvertScaleExact(kSpriteSize)
		* style::DevicePixelRatio();
	auto result = QImage(QSize(s, s), QImage::Format_ARGB32_Premultiplied);
	result.setDevicePixelRatio(style::DevicePixelRatio());
	result.fill(Qt::transparent);
	{
		auto p = QPainter(&result);
		auto hq = PainterHighQualityEnabler(p);
		p.setBrush(Qt::NoBrush);
		p.translate(x, y);
		const auto step = 360. / kTailCount;
		const auto draw = [&](const QPen &stroke) {
			p.setPen(stroke);
			for (auto i = 0; i < kTailCount; i++) {
				p.rotate(step);
				p.drawLine(QPointF(), endTail);
				p.drawLine(startSubtail, endSubtail1);
				p.drawLine(startSubtail, endSubtail2);
			}
		};
		// Bake contrast into the sprite once, including for bright video frames.
		if (contrast) {
			auto edge = pen;
			edge.setColor(QColor(16, 33, 54, 100));
			edge.setWidthF(pen.widthF() * 2.4);
			draw(edge);
		}
		draw(pen);
	}
	return result;
}

// Merging every drop into the full accumulated region repeatedly copies
// hundreds of rectangles. Keep equal-sized batches and merge them in pairs.
class ParticleRegion final {
public:
	void add(QRect rect) {
		if (rect.isEmpty()) {
			return;
		}
		auto part = QRegion(rect);
		for (auto &group : _groups) {
			if (group.isEmpty()) {
				group = std::move(part);
				return;
			}
			part |= group;
			group = QRegion();
		}
		_groups.back() = std::move(part);
	}

	[[nodiscard]] QRegion combined() const {
		auto result = QRegion();
		for (const auto &group : _groups) {
			result |= group;
		}
		return result;
	}

private:
	std::array<QRegion, 9> _groups;
};

// Cache the exposure profile once per depth and velocity. Keep a faint
// dark rim for pale photos, a soft tail and a short moving highlight.
[[nodiscard]] QImage PrepareRainStreak(
		QPointF vector,
		int layer,
		int variant,
		double unit,
		double ratio) {
	const auto pad = std::ceil(2.5 * unit);
	const auto size = QSizeF(std::abs(vector.x()), vector.y()) + QSizeF(2 * pad, 2 * pad);
	auto image = QImage((size * ratio).toSize(), QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(ratio);
	image.fill(Qt::transparent);
	const auto start = QPointF(pad - std::min(vector.x(), 0.), pad);
	const auto line = QLineF(start, start + vector);
	const auto width = unit * (.62 + layer * .26);
	const auto intensity = 78 + 33 * layer + 7 * variant;
	const auto peak = .63 + ((variant * 3) % 5) * .052;
	auto p = QPainter(&image);
	p.setRenderHint(QPainter::Antialiasing);
	auto edge = QLinearGradient(line.p1(), line.p2());
	edge.setColorAt(0., QColor(19, 40, 62, 0));
	edge.setColorAt(.74, QColor(19, 40, 62, 20 + 10 * layer));
	edge.setColorAt(1., QColor(19, 40, 62, 0));
	p.setPen(QPen(edge, width + .95 * unit, Qt::SolidLine, Qt::RoundCap));
	p.drawLine(line);
	auto light = QLinearGradient(line.p1(), line.p2());
	light.setColorAt(0., QColor(192, 220, 247, 0));
	light.setColorAt(.30, QColor(184, 218, 241, intensity / 3));
	light.setColorAt(peak - .13, QColor(206, 233, 255, intensity / 2));
	light.setColorAt(peak, QColor(249, 253, 255, intensity));
	light.setColorAt(.94, QColor(207, 228, 249, intensity * 2 / 3));
	light.setColorAt(1., QColor(201, 230, 255, 0));
	p.setPen(QPen(light, width, Qt::SolidLine, Qt::RoundCap));
	p.drawLine(line);
	p.end();
	return image;
}

[[nodiscard]] QImage PrepareGlassBead() {
	auto image = QImage(24, 24, QImage::Format_ARGB32_Premultiplied);
	image.fill(Qt::transparent);
	auto p = QPainter(&image);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	auto lens = QLinearGradient(12., 1., 12., 23.);
	lens.setColorAt(0., QColor(9, 23, 39, 130));
	lens.setColorAt(.55, QColor(22, 42, 64, 18));
	lens.setColorAt(.88, QColor(213, 237, 255, 117));
	lens.setColorAt(1., QColor(19, 38, 57, 118));
	p.setBrush(lens);
	p.drawEllipse(QRectF(1., 1., 22., 22.));
	p.setBrush(QColor(246, 252, 255, 205));
	p.drawEllipse(QRectF(5., 4., 7., 4.));
	p.end();
	return image;
}

[[nodiscard]] QImage PrepareFirefly() {
	auto image = QImage(48, 48, QImage::Format_ARGB32_Premultiplied);
	auto glow = QRadialGradient(QPointF(24., 24.), 24.);
	glow.setColorAt(0., QColor(255, 255, 227));
	glow.setColorAt(0.10, QColor(255, 250, 169, 250));
	glow.setColorAt(0.20, QColor(239, 247, 118, 135));
	glow.setColorAt(0.52, QColor(212, 245, 90, 43));
	glow.setColorAt(1., QColor(212, 245, 90, 0));
	auto p = QPainter(&image);
	p.setCompositionMode(QPainter::CompositionMode_Source);
	p.fillRect(image.rect(), glow);
	p.end();
	return image;
}

// Render the three colour variations only when the effect changes.
[[nodiscard]] QImage PrepareLeaf(bool sakura, int variant) {
	const auto side = 48;
	auto image = QImage(side, side, QImage::Format_ARGB32_Premultiplied);
	image.fill(Qt::transparent);
	auto p = QPainter(&image);
	p.setRenderHint(QPainter::Antialiasing);
	p.translate(24., 24.);
	p.setPen(Qt::NoPen);
	auto shape = QPainterPath();
	if (sakura) {
		shape.moveTo(0., 21.);
		shape.cubicTo(-18., 11., -20., -14., -4., -21.);
		shape.lineTo(0., -14.);
		shape.lineTo(5., -21.);
		shape.cubicTo(21., -13., 15., 12., 0., 21.);
		constexpr auto pink = std::array{ 0xffb2cc, 0xffd5e0, 0xf98fab };
		auto fill = QLinearGradient(0., -20., 0., 20.);
		fill.setColorAt(0., QColor(255, 232, 240));
		fill.setColorAt(1., QColor::fromRgb(pink[variant]));
		p.fillPath(shape, fill);
	} else {
		constexpr auto amber = std::array{ 0xed8044, 0xffbe43, 0xd95338 };
		shape.moveTo(0., -22.);
		const auto half = std::array{
			QPoint(5, -12), QPoint(10, -15), QPoint(8, -3),
			QPoint(17, -10), QPoint(17, -4), QPoint(23, -4),
			QPoint(18, 3), QPoint(21, 5), QPoint(10, 11),
			QPoint(12, 16), QPoint(0, 13) };
		for (const auto point : half) {
			shape.lineTo(point);
		}
		for (auto i = int(half.size()) - 2; i >= 0; --i) {
			shape.lineTo(-half[i].x(), half[i].y());
		}
		shape.closeSubpath();
		p.fillPath(shape, QColor::fromRgb(amber[variant]));
		p.setPen(QPen(QColor(132, 59, 28, 180), 2., Qt::SolidLine, Qt::RoundCap));
		p.drawLine(1, 21, 0, -11);
		p.drawLine(0, 8, 12, 0);
		p.drawLine(0, 8, -12, 0);
	}
	p.end();
	return image;
}

} // namespace

WallpaperSnow::WallpaperSnow(
	not_null<QWidget*> host,
	bool anchorToWindow,
	std::shared_ptr<WallpaperMotion> motion)
: _host(host)
, _anchorToWindow(anchorToWindow)
, _motion(motion ? std::move(motion) : std::make_shared<WallpaperMotion>())
, _animation([this](crl::time now) {
	// Stop requesting frames when another layer covers the chat.
	if ((!_painted && !_area.isEmpty()) || !_host->isVisible()
			|| _host->window()->isMinimized()) {
		return false;
	}
	_painted = false;
	_motion->advance(now, _last, _speed);
	_last = now;
	const auto previous = _area;
	layout(canvas());
	_host->update(previous.united(_area));
	return true;
}) {
	_seasonTimer.setSingleShot(true);
	_seasonTimer.setTimerType(Qt::PreciseTimer);
	QObject::connect(&_seasonTimer, &QTimer::timeout, &_seasonTimer, [this] {
		_host->update();
	});
}

QRect WallpaperSnow::canvas() const {
	if (!_anchorToWindow) {
		return _host->rect();
	}
	// The player / voice bar moves the chat's top edge. Keep the particle
	// field in window coordinates and move only the visible cutout.
	const auto window = _host->window();
	const auto top = _host->mapTo(window, QPoint()).y();
	return QRect(0, -top, _host->width(), window->height());
}

void WallpaperSnow::layout(QRect canvas) {
	_canvas = canvas;
	const auto w = canvas.width();
	const auto h = canvas.height();
	const auto unit = style::ConvertScaleExact(1.);
	const auto clip = _host->rect();
	auto area = ParticleRegion();
	_lastLayout = _motion->elapsed();
	if (_rain) {
		_rain->layout(*_motion, {
			.size = canvas.size(),
			.unit = unit,
			.density = _density,
			.spread = _spread,
			.compact = !_anchorToWindow,
		}, _slope, canvas.top());
		const auto pad = int(std::ceil(unit * 1.6)) + 1;
		for (const auto &lines : _rain->lines()) {
			for (const auto &line : lines) {
				const auto box = QRectF(line.p1(), line.p2()).normalized();
				area.add(box.toAlignedRect().adjusted(-pad, -pad, pad, pad)
					.intersected(clip));
			}
		}
		for (const auto &bead : _rain->beads()) {
			auto bounds = bead.body;
			if (!bead.trail.isNull()) {
				bounds = bounds.united(QRectF(bead.trail.p1(), bead.trail.p2())
					.normalized().adjusted(-unit, -unit, unit, unit));
			}
			area.add(bounds.toAlignedRect().adjusted(-1, -1, 1, 1).intersected(clip));
		}
		_area = area.combined();
		return;
	}
	const auto snow = (_kind == 1);
	const auto petals = (_kind == 2);
	const auto fireflies = (_kind == 4);
	const auto base = std::clamp(w * double(h) / (24000. * unit * unit), 8., 48.);
	const auto count = std::max(2, int(std::round(base * _density / 100.
		* (snow ? 1. : petals ? 0.75 : 0.6))));
	const auto t = _lastLayout / 1000.;
	_flakes.resize(count);
	for (auto i = 0; i != count; ++i) {
		// Different drift and fall rates at each depth. Keep phases stable
		// when changing the density, speed or size of the viewport.
		const auto seed = (quint32(i) + 71U) * 2654435769U;
		const auto depth = ((seed >> 8) & 255) / 255.;
		const auto phase = (seed & 255) / 256.;
		const auto sway = t * (0.65 + 0.52 * depth) + i * 2.4;
		const auto side = unit * (snow
			? ((i % 5) ? 2. + depth * 3. : 9. + depth * 4.)
			: (petals ? 10. : 14.) + depth * 8.);
		const auto span = h + side * 2.;
		const auto flow = fireflies ? 4. + depth * 7.
			: (snow ? 17. : 24.) + depth * (snow ? 24. : 34.);
		auto &flake = _flakes[i];
		const auto distance = _motion->distance(i, span, phase, unit * flow);
		const auto drift = fireflies ? 12. : 3.;
		const auto offset = std::fmod(distance
			+ unit * drift * (1. + std::cos(sway * 1.7)), span) - side;
		const auto y = canvas.top() + (fireflies ? h - offset : offset);
		const auto wave = std::sin(sway);
		auto x = w * ((seed >> 16) / 65536.) + unit * (
			(snow ? 10. : 19.) * wave
			+ (snow ? 13. : 21.) * std::sin(0.31 * t + phase * 4.));
		if (_angle) {
			const auto across = w + side * 2.;
			x += (offset - h * .5) * _slope;
			x -= std::floor((x + side) / across) * across;
		}
		flake.rect = QRectF(x - side / 2., y - side / 2., side, side);
		if (fireflies) {
			flake.opacity = (0.65 + 0.35 * depth) * (0.56 + 0.39 * std::sin(2.1 * sway));
		} else {
			flake.angle = (snow ? 30. : 78.) * wave + i * 47.;
			flake.tilt = snow ? 1. : 1. - 0.64 * wave * wave;
			flake.opacity = (snow ? 0.32 : 0.55) + depth * 0.32;
		}
		const auto pad = int(std::ceil(side * 0.21)) + 1;
		area.add(flake.rect.toAlignedRect().adjusted(-pad, -pad, pad, pad)
			.intersected(clip));
	}
	_area = area.combined();
}

void WallpaperSnow::stop() {
	if (!_kind) {
		return;
	}
	_kind = 0;
	_lens.reset();
	_animation.stop();
	_seasonTimer.stop();
	_painted = false;
	_canvas = {};
	_area = QRegion();
}

void WallpaperSnow::paint(
		QPainter &p,
		bool paused,
		int kind,
		const Extera::Seasonal::Profiles &profiles,
		bool list,
		const RainSource *source) {
	// Resolve once per local day, including when animations are paused.
	// An obscured host can wait until its next paint to rearm the timer.
	if (kind == Extera::Seasonal::kAuto) {
		if (!_seasonTimer.isActive()) {
			const auto now = QDateTime::currentDateTime();
			kind = Extera::Seasonal::Season(now.date().month());
			const auto next = now.date().addDays(1).startOfDay();
			const auto delay = now.msecsTo(next);
			_seasonTimer.start(delay > 0 ? int(delay) : 60000);
		} else {
			kind = _kind;
		}
	} else if (_seasonTimer.isActive()) {
		_seasonTimer.stop();
	}
	if (kind <= 0 || kind >= int(profiles.size())) {
		stop();
		return;
	}
	const auto &profile = profiles[kind];
	const auto density = profile.amount(list);
	_speed = profile.speed;
	const auto field = canvas();
	const auto changed = (_kind != kind)
		|| (_density != density)
		|| (_angle != profile.angle)
		|| (_spread != profile.spread)
		|| (_canvas != field)
		|| (_lastLayout != _motion->elapsed());
	if (_kind != kind) {
		_kind = kind;
		_flakes.clear();
		_rain.reset();
		_lens.reset();
		_streaks.clear();
		if (kind == Extera::Seasonal::kRain) {
			_rain = std::make_unique<WallpaperRain>();
			_sprites[0] = PrepareGlassBead();
		} else if (kind == 1) {
			_sprites[0] = PrepareSnowflake(QColor(246, 250, 255), true);
		} else if (kind == 4) {
			_sprites[0] = PrepareFirefly();
		} else {
			for (auto i = 0; i != 3; ++i) {
				_sprites[i] = PrepareLeaf(kind == 2, i);
			}
		}
	}
	if (changed) {
		_density = density;
		if (_angle != profile.angle) {
			_streaks.clear();
		}
		_angle = profile.angle;
		_spread = profile.spread;
		_slope = std::tan(qDegreesToRadians(double(_angle)));
		const auto previous = _area;
		layout(field);
		if (!previous.isEmpty()) {
			_host->update(previous.united(_area));
		}
	}
	if (paused || anim::Disabled() || PowerSaving::On(PowerSaving::kChatBackground)) {
		_animation.stop();
	} else if (!_animation.animating()) {
		_last = crl::now();
		_animation.start();
	}
	_painted = true;
	p.save();
	p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
	if (_rain) {
		const auto unit = style::ConvertScaleExact(1.);
		const auto ratio = p.device()->devicePixelRatioF();
		if (_streakUnit != unit || _streakRatio != ratio || _streaks.empty()) {
			_streakUnit = unit;
			_streakRatio = ratio;
			_streaks.assign(WallpaperRain::kLayers * WallpaperRain::kVariants, QImage());
		}
		const auto pad = std::ceil(2.5 * unit);
		for (auto layer = 0; layer != WallpaperRain::kLayers; ++layer) {
			const auto &lines = _rain->lines()[layer];
			for (auto i = 0; i != int(lines.size()); ++i) {
				const auto &line = lines[i];
				const auto v = _rain->variant(layer, i);
				auto &streak = _streaks[layer * WallpaperRain::kVariants + v];
				if (streak.isNull()) {
					streak = PrepareRainStreak(line.p2() - line.p1(), layer, v, unit, ratio);
				}
				p.drawImage(QPointF(std::min(line.x1(), line.x2()) - pad, line.y1() - pad), streak);
			}
		}
		if (source && !source->frame.isNull()) {
			if (!_lens) {
				_lens = std::make_unique<RainLens>();
			}
			_lens->paint(p, *_rain, *source);
		}
		const auto opacity = p.opacity();
		p.setPen(QPen(QColor(205, 231, 255, 50), 1.4 * unit, Qt::SolidLine, Qt::RoundCap));
		for (const auto &bead : _rain->beads()) {
			p.setOpacity(opacity * bead.opacity);
			if (!bead.trail.isNull()) {
				p.drawLine(bead.trail);
			}
			p.drawImage(bead.body, _sprites[0]);
		}
		p.setOpacity(opacity);
	} else if (kind == 1) {
		p.setPen(QPen(QColor(16, 33, 54, 112), style::ConvertScaleExact(0.8)));
		p.setBrush(QColor(246, 250, 255));
	}
	const auto opacity = p.opacity();
	for (auto i = 0; i != int(_flakes.size()); ++i) {
		const auto &flake = _flakes[i];
		p.setOpacity(opacity * flake.opacity);
		if (kind == 4) {
			p.drawImage(flake.rect, _sprites[0]);
		} else if (kind == 1 && i % 5) {
			p.drawEllipse(flake.rect);
		} else {
			p.save();
			p.translate(flake.rect.center());
			p.rotate(flake.angle);
			p.scale(flake.tilt, 1.);
			p.drawImage(flake.rect.translated(-flake.rect.center()),
				_sprites[kind == 1 ? 0 : i % 3]);
			p.restore();
		}
	}
	p.restore();
}

Snowflakes::Snowflakes(Fn<void(const QRect &r)> updateCallback)
: _lifeLength({ 300 * 2, 100 * 2 })
, _deathTime({ 2000 * 5, 100 * 5 })
, _scale({ 60, 100 })
, _velocity({ 20 * 7, 4 * 7 })
, _angle({ 70, 40 })
, _relativeX({ 0, 100 })
, _relativeY({ -10, 70 })
, _appearProgressTill(200. / _deathTime.from)
, _disappearProgressAfter(_appearProgressTill)
, _dotMargins(3., 3., 3., 3.)
, _renderMargins(1., 1., 1., 1.)
, _animation([=](crl::time now) {
	if (now > _nextBirthTime && !_paused.at) {
		createParticle(now);
	}
	if (_rectToUpdate.isValid()) {
		updateCallback(base::take(_rectToUpdate));
	}
}) {
	{
		const auto from = _deathTime.from + _deathTime.length;
		auto r = bytes::vector(from + 1);
		base::RandomFill(r.data(), r.size());

		const auto now = crl::now();
		for (auto i = -from; i < 0; i += randomInterval(_lifeLength, r[-i])) {
			createParticle(now + i);
		}
		updateCallback(_rectToUpdate);
	}
	if (!anim::Disabled()) {
		_animation.start();
	}
}

int Snowflakes::randomInterval(
		const Interval &interval,
		const bytes::type &random) const {
	return interval.from + (uchar(random) % interval.length);
}

crl::time Snowflakes::timeNow() const {
	return _paused.at ? _paused.at : (crl::now() - _paused.diff);
}

void Snowflakes::paint(QPainter &p, const QRectF &rect) {
	const auto opacity = p.opacity();
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(_brush);
	const auto now = timeNow();
	for (const auto &particle : _particles) {
		const auto progress = (now - particle.birthTime)
			/ float64(particle.deathTime - particle.birthTime);
		if (progress > 1.) {
			continue;
		}
		const auto appearProgress = std::clamp(
			progress / _appearProgressTill,
			0.,
			1.);
		const auto dissappearProgress = 1.
			- (std::clamp(progress - _disappearProgressAfter, 0., 1.)
				/ (1. - _disappearProgressAfter));

		p.setOpacity(appearProgress * dissappearProgress * opacity);

		const auto startX = rect.x() + rect.width() * particle.relativeX;
		const auto startY = rect.y() + rect.height() * particle.relativeY;
		const auto endX = startX + particle.velocityX;
		const auto endY = startY + particle.velocityY;

		const auto x = anim::interpolateF(startX, endX, progress);
		const auto y = anim::interpolateF(startY, endY, progress);

		if (particle.type == Type::Dot) {
			const auto renderRect = QRectF(x, y, 0., 0.)
				+ _dotMargins * particle.scale;
			p.drawEllipse(renderRect);
			_rectToUpdate |= renderRect.toRect() + _renderMargins;
		} else if (particle.type == Type::Snowflake) {
			const auto s = _sprite.size() / style::DevicePixelRatio();
			const auto h = s.height() / 2.;
			const auto pos = QPointF(x - h, y - h);
			p.drawImage(pos, _sprite);
			_rectToUpdate |= QRectF(pos, s).toRect() + _renderMargins;
		}
	}
	p.setOpacity(opacity);
}

void Snowflakes::setPaused(bool paused) {
	paused |= anim::Disabled();
	if (paused) {
		_paused.diff = 0;
		_paused.at = crl::now();
	} else {
		_paused.diff = _paused.at ? (crl::now() - _paused.at) : 0;
		_paused.at = 0;
	}
}

void Snowflakes::setBrush(QBrush brush) {
	_brush = std::move(brush);
	_sprite = PrepareSnowflake(_brush);
}

void Snowflakes::createParticle(crl::time now) {
	constexpr auto kRandomSize = 9;
	auto random = bytes::vector(kRandomSize);
	base::RandomFill(random.data(), random.size());

	auto i = 0;
	auto next = [&] { return random[i++]; };

	_nextBirthTime = now + randomInterval(_lifeLength, next());

	const auto angle = randomInterval(_angle, next());
	const auto velocity = randomInterval(_velocity, next());
	auto particle = Particle{
		.birthTime = now,
		.deathTime = now + randomInterval(_deathTime, next()),
		.scale = float64(randomInterval(_scale, next())) / 100.,
		.relativeX = float64(randomInterval(_relativeX, next())) / 100.,
		.relativeY = float64(randomInterval(_relativeY, next())) / 100.,
		.velocityX = std::cos(M_PI / 180. * angle) * velocity,
		.velocityY = std::sin(M_PI / 180. * angle) * velocity,
		.type = ((uchar(next()) % 2) == 1 ? Type::Snowflake : Type::Dot),
	};
	for (auto i = 0; i < _particles.size(); i++) {
		if (particle.birthTime > _particles[i].deathTime) {
			_particles[i] = particle;
			return;
		}
	}
	_particles.push_back(particle);
}


} // namespace Ui
