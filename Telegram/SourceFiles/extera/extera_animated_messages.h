#pragma once

#include "base/basic_types.h"

#include <crl/crl_time.h>
#include <QtGui/QPainter>
#include <QtGui/QRegion>
#include <QtGui/QTransform>
#include <optional>
#include <memory>

class HistoryItem;
struct FullMsgId;

// Entrance animation of new messages, after the "Animated Messages" plugin
// by Natu: the same twelve styles, speeds, presets and intensity.
namespace Extera::AnimatedMessages {

struct Frame {
	float64 opacity = 1.;
	QTransform transform;
	bool direct = false;
};

class Controller final {
public:
	Controller();
	~Controller();

	void mark(not_null<HistoryItem*> item);
	void rekey(FullMsgId oldId, FullMsgId newId);
	void beginPaint(bool enabled);
	[[nodiscard]] std::optional<Frame> messageFrame(
		not_null<HistoryItem*> item,
		QSize size,
		int dateBand,
		int top,
		int visibleTop,
		int visibleBottom);
	[[nodiscard]] std::optional<Frame> dateFrame(
		FullMsgId id,
		int width,
		int band) const;
	void drawFrame(
		QPainter &p,
		const Frame &frame,
		FullMsgId id,
		QSize size,
		int ratio,
		Fn<void(QPainter&)> draw);
	void finishPaint();
	[[nodiscard]] QRegion advance(crl::time now);
	[[nodiscard]] bool animating() const;

private:
	struct State;
	std::unique_ptr<State> _state;
};

} // namespace Extera::AnimatedMessages
