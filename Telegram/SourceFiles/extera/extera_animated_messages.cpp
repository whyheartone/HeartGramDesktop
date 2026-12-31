#include "extera/extera_animated_messages.h"

#include "base/flat_map.h"
#include "data/data_document.h"
#include "data/data_session.h"
#include "base/unixtime.h"
#include "data/data_peer.h"
#include "extera/extera_config.h"
#include "history/history.h"
#include "history/history_item.h"

#include <QtCore/QtMath>
#include <QtGui/QImage>

#include <array>
#include <unordered_set>
#include <cmath>

namespace Extera::AnimatedMessages {
namespace {

struct Entry {
	QImage snapshot;
	QRect bounds;
	crl::time start = 0;
	bool gentle = false;
	bool dateOnly = false;
	int duration = 0;
	int style = 0;
	float64 intensity = 1.;
	float64 sign = 1.;
	bool reduce = false;
	bool darkSafe = true;
	int dateStyle = 0;
	int dateDuration = 0;
	float64 dateScale = 0.65;
	float64 dateTension = 4.;
};

[[nodiscard]] float64 Clamp(float64 value, float64 a, float64 b) {
	return std::min(std::max(value, a), b);
}

[[nodiscard]] float64 Decelerate(float64 t) {
	return 1. - (1. - t) * (1. - t);
}

[[nodiscard]] float64 AccelerateDecelerate(float64 t) {
	return (std::cos((t + 1.) * M_PI) / 2.) + 0.5;
}

[[nodiscard]] float64 Overshoot(float64 t, float64 tension) {
	t -= 1.;
	return t * t * ((tension + 1.) * t + tension) + 1.;
}

struct Profile {
	int style;
	int speed;
};

[[nodiscard]] Profile PresetProfile(int preset) {
	switch (preset) {
	case 0: return { 0, 1 };
	case 1: return { 4, 1 };
	case 2: return { 6, 2 };
	}
	return { 9, 3 };
}

[[nodiscard]] uint32 Seed(uint64 dialog, bool outgoing) {
	auto h = uint32(2166136261U);
	const auto mix = [&](uint64 value) {
		for (auto i = 0; i != 8; ++i) {
			h = (h ^ uint32(value & 0xFF)) * 16777619U;
			value >>= 8;
		}
	};
	mix(dialog);
	mix(outgoing ? 1 : 0);
	mix(uint64(Int(u"am_profile"_q)));
	return h;
}

[[nodiscard]] Entry MakeEntry(not_null<HistoryItem*> item, crl::time now) {
	static const auto speeds = std::array<float64, 4>{ 0.5, 1., 1.5, 2. };
	static const auto intensities = std::array<float64, 4>{
		0.5, 1., 1.4, 1.8
	};
	const auto outgoing = item->out();
	const auto follow = Bool(u"am_follow_profile"_q);
	const auto profile = PresetProfile(Int(u"am_profile"_q));
	auto style = follow ? profile.style : Int(u"am_style"_q);
	auto speed = follow ? profile.speed : Int(u"am_speed"_q);
	auto intensity = intensities[std::clamp(Int(u"am_intensity"_q), 0, 3)];
	const auto reduce = Bool(u"am_reduce_motion"_q);
	if (Bool(u"am_random_chat"_q)) {
		const auto seed = Seed(item->history()->peer->id.value, outgoing);
		const auto mode = Int(u"am_random_mode"_q);
		if (mode >= 1) {
			style = int((seed ^ 0xA53) % 12);
		}
		if (mode >= 2) {
			speed = int((seed ^ 0xB19) % 4);
		}
	}
	style = std::clamp(style, 0, 11);
	speed = std::clamp(speed, 0, 3);
	if (reduce && (style == 3 || style == 5 || style == 9 || style == 11)) {
		style = follow ? 0 : 4;
	}
	const auto base = speeds[speed];
	const auto it = Clamp(intensity, 0.5, 2.);
	auto duration = int(620 / base);
	duration = int(duration * (1. / std::max(0.75, std::min(it, 1.6))));
	duration = std::clamp(duration, 170, 920);
	static const auto dateDurations = std::array<int, 4>{ 820, 600, 420, 260 };
	static const auto dateTensions = std::array<float64, 4>{ 2., 4., 6., 8. };
	static const auto dateScales = std::array<float64, 4>{ 0.8, 0.65, 0.5, 0.35 };
	const auto dateSpeed = std::clamp(Int(u"am_date_speed"_q), 0, 3);
	return {
		.start = now,
		.duration = duration,
		.style = style,
		.intensity = it,
		.sign = 1.,
		.reduce = reduce,
		.darkSafe = Bool(u"am_dark_safe"_q),
		.dateStyle = std::clamp(Int(u"am_date_style"_q), 0, 3),
		.dateDuration = dateDurations[dateSpeed],
		.dateScale = dateScales[std::clamp(Int(u"am_date_size"_q), 0, 3)],
		.dateTension = dateTensions[dateSpeed],
	};
}

// Invalidate the travel of this row only. A horizontal slide or a
// shrinking bubble does not need an extra viewport above and below it.
[[nodiscard]] QRect TravelBounds(const Entry &e, QSize size, int top, int band) {
	if (e.dateOnly) {
		const auto pad = std::max(14, band) + 1;
		return QRect(0, top - pad, size.width(), band + 2 * pad);
	}
	const auto h = size.height();
	auto above = 0;
	auto below = 0;
	if (e.gentle) {
		below = e.reduce ? 0 : int(std::ceil(std::min(12., h * 0.15) * e.intensity));
	} else {
		switch (e.style) {
		case 0: case 1: case 8: break;
		case 2: below = int(std::ceil(h * 1.05 * e.intensity)); break;
		case 3: case 9:
			// The perspective distance below bounds vertical travel by
			// half a row on either side, regardless of the window width.
			above = below = (h + 1) / 2;
			break;
		case 4: above = below = int(std::ceil(h * 0.32 * e.intensity)); break;
		case 5:
			// In dark-safe mode the spinning preset only scales down.
			if (!e.darkSafe && !e.reduce) {
				above = below = std::max(h, size.width());
			}
			break;
		case 7: above = below = h / 4; break;
		case 10: below = int(std::ceil(h * 0.16 * e.intensity)); break;
		default: above = below = std::max(h, size.width()); break;
		}
		if (e.dateDuration && band) {
			above = std::max(above, band);
			below = std::max(below, band);
		}
	}
	return QRect(0, top - above - 1, size.width(), h + above + below + 2);
}

[[nodiscard]] std::optional<Frame> DateFrame(
		const Entry &e,
		crl::time elapsed,
		int width,
		int band) {
	if (elapsed >= e.dateDuration) {
		return std::nullopt;
	}
	const auto linear = elapsed < 0
		? 0.
		: Clamp(float64(elapsed) / e.dateDuration, 0., 1.);
	const auto cx = width / 2.;
	const auto cy = band / 2.;
	auto transform = QTransform();
	transform.translate(cx, cy);
	auto opacity = 1.;
	switch (e.dateStyle) {
	case 0: {
		const auto t = Overshoot(linear, e.dateTension);
		const auto scale = e.dateScale + (1. - e.dateScale) * t;
		transform.translate(0., 14. * (1. - t));
		transform.scale(scale, scale);
		opacity = Clamp(linear * 2., 0., 1.);
	} break;
	case 1: {
		const auto t = Decelerate(linear);
		transform.translate(-48. * (1. - t), 0.);
		opacity = t;
	} break;
	case 2: {
		const auto t = AccelerateDecelerate(linear);
		transform.rotate(90. * (1. - t), Qt::XAxis);
		opacity = Clamp(linear * 2., 0., 1.);
	} break;
	default: {
		const auto pulse = 1. + 0.18 * std::sin(M_PI * linear);
		transform.scale(pulse, pulse);
		opacity = Clamp(linear * 3., 0.35, 1.);
	} break;
	}
	transform.translate(-cx, -cy);
	return Frame{ .opacity = opacity, .transform = transform };
}

} // namespace

struct Controller::State {
	std::unordered_set<FullMsgId> pending;
	base::flat_map<FullMsgId, Entry> entries;
	bool enabled = false;
	bool opening = true;
	crl::time now = 0;
	bool painted = false;
	crl::time nextStart = 0;
	crl::time wall = 0;

	void sample(crl::time tick) {
		if (tick <= wall) {
			return;
		}
		const auto delta = tick - wall;
		wall = tick;
		// Keep the display clock at normal refresh rates. A short decoding
		// stall should not consume most of a reveal in a single paint.
		now += (entries.empty() || delta >= 250)
			? delta
			: std::min<crl::time>(delta, 24);
	}
};

Controller::Controller() : _state(std::make_unique<State>()) {
}

Controller::~Controller() = default;

void Controller::rekey(FullMsgId oldId, FullMsgId newId) {
	auto &entries = _state->entries;
	if (const auto i = entries.find(oldId); i != end(entries)) {
		auto entry = std::move(i->second);
		entry.snapshot = QImage();
		entries.erase(i);
		entries[newId] = std::move(entry);
	}
	if (_state->pending.erase(oldId)) {
		_state->pending.emplace(newId);
	}
}

void Controller::mark(not_null<HistoryItem*> item) {
	if (item->out() && Bool(u"am_native_send"_q)) {
		item->history()->owner().rememberMessageEntrance(item->fullId());
		return;
	}
	if (Bool(u"am_enabled"_q) && !Bool(u"weak_device_mode"_q)) {
		if (_state->pending.size() >= 512) {
			_state->pending.erase(_state->pending.begin());
		}
		_state->pending.emplace(item->fullId());
	}
}

void Controller::beginPaint(bool enabled) {
	// Use a single clock sample even when painting a long list of media.
	_state->enabled = enabled;
	_state->sample(crl::now());
}

void Controller::drawFrame(
		QPainter &p,
		const Frame &frame,
		FullMsgId id,
		QSize size,
		int ratio,
		Fn<void(QPainter&)> draw) {
	auto &entries = _state->entries;
	const auto i = entries.find(id);
	auto image = QImage();
	if (!frame.direct && i != entries.end()) {
		auto &cached = i->second.snapshot;
		const auto pixels = size * ratio;
		if (cached.size() != pixels || cached.devicePixelRatio() != ratio) {
			cached = QImage();
			// Bound physical pixels across rows, including high-DPI displays.
			auto budget = int64(24 * 1024 * 1024);
			for (const auto &[key, other] : entries) {
				budget -= other.snapshot.sizeInBytes();
			}
			if (int64(pixels.width()) * pixels.height() * 4 <= budget) {
				image = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
				if (!image.isNull()) {
					image.setDevicePixelRatio(ratio);
					image.fill(Qt::transparent);
					{
						auto painter = QPainter(&image);
						draw(painter);
					}
					// Rendering can cause a view to be rekeyed.
					if (const auto current = entries.find(id); current != entries.end()) {
						current->second.snapshot = image;
					}
				}
			}
		} else {
			image = cached;
		}
	}
	p.save();
	p.setOpacity(p.opacity() * frame.opacity);
	p.setTransform(frame.transform, true);
	if (image.isNull()) {
		draw(p);
	} else {
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		p.drawImage(0, 0, image);
	}
	p.restore();
}

void Controller::finishPaint() {
	if (_state->painted) {
		_state->opening = false;
	}
}

QRegion Controller::advance(crl::time tick) {
	_state->sample(tick);
	const auto now = _state->now;
	auto result = QRegion();
	auto &entries = _state->entries;
	for (auto i = entries.begin(); i != entries.end();) {
		auto &e = i->second;
		const auto elapsed = now - e.start;
		// Staggered rows already painted their initial, stationary frame.
		if (_state->enabled && elapsed < 0) {
			++i;
			continue;
		}
		// Invalidate once more when finishing, including off-screen or
		// partially repainted rows, to clear the last transformed pixels.
		result += e.bounds;
		if (!_state->enabled
				|| elapsed >= std::max(e.duration, e.dateDuration)) {
			i = entries.erase(i);
		} else {
			// Only narrow the next repaint after clearing the whole row.
			e.dateOnly = elapsed >= e.duration;
			if (e.dateOnly) {
				e.snapshot = QImage();
			}
			++i;
		}
	}
	return result;
}

bool Controller::animating() const {
	return !_state->entries.empty();
}

std::optional<Frame> Controller::dateFrame(
		FullMsgId id,
		int width,
		int band) const {
	if (!_state->enabled || !band) {
		return {};
	}
	const auto &entries = _state->entries;
	const auto i = entries.find(id);
	if (i == entries.end() || !i->second.dateDuration) {
		return {};
	}
	const auto &e = i->second;
	return DateFrame(e, _state->now - e.start, width, band);
}

std::optional<Frame> Controller::messageFrame(
		not_null<HistoryItem*> item,
		QSize size,
		int dateBand,
		int top,
		int visibleTop,
		int visibleBottom) {
	if (!_state->enabled || size.isEmpty() || visibleBottom <= visibleTop
			|| top >= visibleBottom || top + size.height() <= visibleTop
			|| item->isSponsored()) {
		return {};
	}
	_state->painted = true;
	auto &entries = _state->entries;
	const auto id = item->fullId();
	auto i = entries.find(id);
	if (i == end(entries)) {
		const auto pending = _state->pending.erase(id) != 0;
		if (!item->history()->owner().rememberMessageEntrance(id)) {
			return {};
		}
		// Very tall rich pages would allocate a snapshot far larger than
		// the visible area and discard Telegram's normal paint clipping.
		if (size.height() > 2 * (visibleBottom - visibleTop)) {
			return {};
		}
		const auto age = base::unixtime::now() - item->date();
		const auto live = pending || (age >= 0 && age < 3) || item->isSending();
		if (live && item->out() && Bool(u"am_native_send"_q)) {
			return {};
		}
		const auto opening = _state->opening;
		if (!live && !(opening ? Bool(u"am_on_open"_q) : Bool(u"am_on_scroll"_q))) {
			return {};
		}
		const auto now = _state->now;
		auto entry = MakeEntry(item, now);
		if (live) {
			// Gradually shorten the gap so long bursts don't hit a hard cutoff.
			const auto delay = std::clamp<crl::time>(_state->nextStart - now, 0, 192);
			entry.start = now + delay;
			_state->nextStart = entry.start + std::max<crl::time>(1, (192 - delay) / 8);
		} else if (opening) {
			// A bounded wave from the bottom, independent of paint order.
			const auto distance = std::max(0, visibleBottom - top - size.height());
			entry.start += 160 * distance / (visibleBottom - visibleTop);
		}
		entry.gentle = !live && !opening;
		if (entry.gentle) {
			entry.duration = std::clamp(entry.duration / 2, 190, 320);
			entry.dateDuration = 0;
		}
		if (!dateBand || !Bool(u"am_dates"_q)) {
			entry.dateDuration = 0;
		}
		i = entries.emplace(id, entry).first;
	}
	auto &e = i->second;
	e.bounds = TravelBounds(e, size, top, dateBand);
	const auto elapsed = _state->now - e.start;
	if (elapsed >= e.duration) {
		return {};
	}
	// Delayed rows must wait at the initial transform, not jump there
	// from an untransformed ghost on the first frame after the delay.
	const auto linear = Clamp(float64(elapsed) / e.duration, 0., 1.);
	if (e.gentle) {
		const auto progress = Decelerate(linear);
		auto transform = QTransform();
		if (!e.reduce) {
			transform.translate(0., std::min(12., size.height() * 0.15)
				* e.intensity * (1. - progress));
		}
		return Frame{
			.opacity = 0.05 + 0.95 * progress,
			.transform = transform,
			.direct = (item->media() != nullptr),
		};
	}
	// the plugin measures a phone-wide cell; here a bubble is much narrower
	const auto w = float64(std::min(size.width(), 420));
	const auto h = float64(size.height());
	const auto it = e.intensity;
	const auto sign = e.sign;
	const auto rm = e.reduce;
	const auto dsafe = e.darkSafe;
	const auto calm = rm ? 0.55 : 1.;

	auto t = Decelerate(linear);
	auto dx = 0., dy = 0., rotation = 0., rotationX = 0., rotationY = 0.;
	auto scale0 = 1.;
	auto wobble = false;
	const auto from = [&](float64 start) {
		return start * (1. - t);
	};

	switch (e.style) {
	case 0: {
		scale0 = rm || dsafe ? 0.90 : (0.86 - 0.08 * (it - 1.));
		scale0 = Clamp(scale0, dsafe ? 0.78 : 0.65, 0.94);
	} break;
	case 1: dx = w * 0.55 * it * sign * calm; break;
	case 2: dy = h * 1.05 * it * calm; break;
	case 3: {
		rotationY = (dsafe ? 55. : 90.) * it * sign * calm;
		scale0 = dsafe ? 0.96 : 0.90;
		t = AccelerateDecelerate(linear);
	} break;
	case 4: {
		dy = h * 0.32 * it * calm;
		auto tension = 1.8 * (0.85 + 0.22 * it);
		if (rm || dsafe) {
			tension = 1.15;
		}
		t = Overshoot(linear, tension);
	} break;
	case 5: {
		if (rm || dsafe) {
			scale0 = 0.90;
		} else {
			rotation = 200. * it * sign;
			scale0 = 0.55;
			t = AccelerateDecelerate(linear);
		}
	} break;
	case 6: {
		rotation = (10. + 8. * it) * sign * calm;
		scale0 = dsafe ? 0.92 : 0.86;
		t = Overshoot(linear, (rm || dsafe) ? 1.05 : 1.6);
	} break;
	case 7: {
		scale0 = dsafe ? 0.90 : 0.78;
		t = Overshoot(linear, (rm || dsafe) ? 1.1 : 2.2);
	} break;
	case 8: dx = -w * 0.55 * it * sign * calm; break;
	case 9: {
		rotationX = (dsafe ? 35. : 60.) * sign * calm;
		scale0 = dsafe ? 0.92 : 0.72;
		t = Overshoot(linear, (rm || dsafe) ? 1.1 : 2.1);
	} break;
	case 10: {
		scale0 = dsafe ? 0.92 : 0.70;
		dy = h * 0.16 * it * calm;
	} break;
	default: {
		dx = w * 0.20 * it * sign * calm;
		wobble = true;
		t = AccelerateDecelerate(linear);
	} break;
	}

	auto angle = from(rotation);
	if (wobble) {
		const auto a1 = (dsafe ? 5. : 8.) * sign * calm;
		// 0 -> a1 -> -a1 -> a1/2 -> 0 over the animation, as in the plugin
		const auto keys = std::array<float64, 5>{ a1, a1, -a1, a1 * 0.5, 0. };
		const auto position = t * 4.;
		const auto index = std::min(int(position), 3);
		const auto local = AccelerateDecelerate(position - index);
		angle = keys[index] + (keys[index + 1] - keys[index]) * local;
	}
	const auto scale = scale0 + (1. - scale0) * t;
	// pivot near the side the bubble sits on, not the middle of the row
	const auto fullWidth = float64(size.width());
	const auto pivotX = item->out()
		? std::max(fullWidth - 160., fullWidth / 2.)
		: std::min(160., fullWidth / 2.);
	auto transform = QTransform();
	transform.translate(pivotX + from(dx), h / 2. + from(dy));
	if (angle != 0.) {
		transform.rotate(angle);
	}
	// Qt's default perspective distance is 1024. A wide row pivoted near
	// one side can cross the projection plane. Keep at least twice the
	// pivot-to-edge distance, preserving the original effect on small rows.
	if (rotationY != 0.) {
		const auto reach = std::max(pivotX, fullWidth - pivotX);
		transform.rotate(from(rotationY), Qt::YAxis, std::max(1024., 2. * reach));
	}
	if (rotationX != 0.) {
		transform.rotate(from(rotationX), Qt::XAxis, std::max(1024., h));
	}
	transform.scale(scale, scale);
	transform.translate(-pivotX, -h / 2.);
	// A snapshot would freeze the first frame and prevent the streaming
	// player from receiving markFrameShown() until the reveal ends.
	const auto media = item->media();
	const auto document = media ? media->document() : nullptr;
	const auto alpha0 = dsafe ? 0.05 : 0.;
	return Frame{
		.opacity = alpha0 + (1. - alpha0) * Clamp(Decelerate(linear), 0., 1.),
		.transform = transform,
		.direct = document && (document->isVideoFile() || document->isAnimation()),
	};
}

} // namespace Extera::AnimatedMessages
