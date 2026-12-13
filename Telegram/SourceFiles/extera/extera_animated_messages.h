#pragma once

#include "base/basic_types.h"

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
};

struct Frames {
	bool direct = false;
	std::optional<Frame> message;
	// For the date separator band (dateBand px at the top of the element).
	std::optional<Frame> date;
};

class Controller final {
public:
	Controller();
	~Controller();

	void mark(not_null<HistoryItem*> item);
	void rekey(FullMsgId oldId, FullMsgId newId);
	[[nodiscard]] Frames framesFor(not_null<HistoryItem*> item, QSize size, int dateBand,
		int top, int visibleTop, int visibleBottom);
	void finishPaint();
	[[nodiscard]] bool running();

private:
	struct State;
	std::unique_ptr<State> _state;
};

} // namespace Extera::AnimatedMessages
