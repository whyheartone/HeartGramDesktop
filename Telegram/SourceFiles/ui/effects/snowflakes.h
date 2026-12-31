/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "ui/effects/animations.h"

#include <memory>
#include <QtCore/QTimer>
#include <QtGui/QRegion>

namespace Ui {

// Shared by the wallpaper and message overlay of one window. Each view
// still owns its sprites, invalidation region and animation callback.
class WallpaperMotion final {
public:
	void advance(crl::time now, crl::time previous, int speed);
	[[nodiscard]] float64 elapsed() const { return _elapsed; }
	[[nodiscard]] float64 distance(int index, float64 span, float64 phase, float64 rate);

private:
	struct Travel {
		float64 position = -1.;
		float64 sampledAt = 0.;
	};
	std::vector<Travel> _travel;
	crl::time _tick = 0;
	float64 _elapsed = 0.;
};

class WallpaperSnow final {
public:
	explicit WallpaperSnow(
		not_null<QWidget*> host,
		bool anchorToWindow = false,
		std::shared_ptr<WallpaperMotion> motion = {});
	void paint(QPainter &p, bool paused, int kind, int density, int speed);

private:
	[[nodiscard]] QRect canvas() const;
	void layout(QRect canvas);

	const not_null<QWidget*> _host;
	struct Flake {
		QRectF rect;
		float64 angle = 0.;
		float64 tilt = 1.;
		float64 opacity = 1.;
	};
	QImage _sprites[3];
	std::vector<Flake> _flakes;
	const bool _anchorToWindow;
	QRect _canvas;
	QTimer _seasonTimer;
	int _kind = 0;
	int _density = 100;
	int _speed = 100;
	QRegion _area;
	crl::time _last = 0;
	const std::shared_ptr<WallpaperMotion> _motion;
	float64 _lastLayout = 0.;
	bool _painted = false;
	Animations::Basic _animation;

};

class Snowflakes final {
public:
	Snowflakes(Fn<void(const QRect &r)> updateCallback);

	void paint(QPainter &p, const QRectF &rect);
	void setPaused(bool paused);
	void setBrush(QBrush brush);

private:
	enum class Type {
		Dot,
		Snowflake,
	};

	struct Interval {
		int from = 0;
		int length = 0;
	};

	struct Particle {
		crl::time birthTime = 0;
		crl::time deathTime = 0;
		float64 scale = 0.;
		float64 alpha = 0.;
		float64 relativeX = 0.; // Relative to a width.
		float64 relativeY = 0.; // Relative to a height.
		float64 velocityX = 0.;
		float64 velocityY = 0.;
		Type type;
	};

	void createParticle(crl::time now);
	[[nodiscard]] crl::time timeNow() const;
	[[nodiscard]] int randomInterval(
		const Interval &interval,
		const gsl::byte &random) const;

	const Interval _lifeLength;
	const Interval _deathTime;
	const Interval _scale;
	const Interval _velocity;
	const Interval _angle;
	const Interval _relativeX;
	const Interval _relativeY;

	const float64 _appearProgressTill;
	const float64 _disappearProgressAfter;
	const QMarginsF _dotMargins;
	const QMargins _renderMargins;

	Ui::Animations::Basic _animation;
	QImage _sprite;

	std::vector<Particle> _particles;

	crl::time _nextBirthTime = 0;
	struct {
		crl::time diff = 0;
		crl::time at = 0;
	} _paused;
	QBrush _brush;

	QRect _rectToUpdate;

};

} // namespace Ui
