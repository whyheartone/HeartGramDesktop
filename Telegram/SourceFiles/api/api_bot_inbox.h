#pragma once

#include "base/timer.h"
#include "data/data_msg_id.h"

#include <list>
#include <map>

namespace Main {
class Session;
} // namespace Main

namespace Api {

class BotInbox final {
public:
	struct State {
		int pts = 0;
		int date = 0;
		int qts = 0;
		int seq = 0;
	};

	BotInbox(not_null<Main::Session*> session, Fn<State()> state);

	[[nodiscard]] static bool HasSavedState(not_null<Main::Session*> session);
	[[nodiscard]] State restore();
	void remember(const MTPMessage &message, bool edit = false);
	void rememberSent(PeerId peer, const QString &text, const MTPDupdateShortSentMessage &data);
	void forget(PeerId peer, const QVector<MTPint> &ids);
	void saveSoon();
	void flush();

private:
	struct Entry {
		FullMsgId id;
		PeerId sender;
		QByteArray bytes;
	};

	void store(FullMsgId id, PeerId sender, QByteArray bytes);
	void remove(FullMsgId id);

	const not_null<Main::Session*> _session;
	const Fn<State()> _state;
	base::Timer _timer;
	std::list<Entry> _messages;
	std::map<FullMsgId, std::list<Entry>::iterator> _index;
	int _size = 0;
};

} // namespace Api
