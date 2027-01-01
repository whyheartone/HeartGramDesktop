#include "api/api_bot_inbox.h"

#include "base/flat_set.h"
#include "core/version.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_types.h"
#include "history/history.h"
#include "main/main_session.h"
#include "storage/serialize_peer.h"
#include "storage/storage_account.h"

#include <QtCore/QDataStream>
#include <QtCore/QIODevice>

namespace Api {
namespace {

constexpr auto kKey = "heartgram.botInbox.v1";
constexpr auto kMaxMessages = 1000;
constexpr auto kMaxBytes = 2 * 1024 * 1024;
constexpr auto kMaxEntry = 128 * 1024;

[[nodiscard]] bool Storable(const MTPDmessage &data) {
	if (data.vttl_period() || data.is_noforwards() || data.vquick_reply_shortcut_id()) {
		return false;
	}
	const auto media = data.vmedia();
	return !media || media->match([](const MTPDmessageMediaPhoto &photo) {
		return !photo.vttl_seconds();
	}, [](const MTPDmessageMediaDocument &document) {
		return !document.vttl_seconds();
	}, [](const auto &) {
		return true;
	});
}

[[nodiscard]] PeerId Sender(const MTPDmessage &message) {
	const auto from = message.vfrom_id();
	return from ? peerFromMTP(*from) : PeerId();
}

[[nodiscard]] BotInbox::State ReadHeader(
		QDataStream &in,
		PeerId self,
		qint32 &version,
		qint32 &count) {
	auto account = quint64();
	auto state = BotInbox::State();
	in >> account >> version >> state.pts >> state.date >> state.qts >> state.seq >> count;
	if (in.status() != QDataStream::Ok
		|| in.device()->bytesAvailable() < qint64(sizeof(qint32))
		|| account != SerializePeerId(self)
		|| version <= 0 || version > AppVersion
		|| state.pts <= 0 || state.date <= 0 || state.seq < 0
		|| count < 0 || count > 2 * kMaxMessages) {
		return {};
	}
	return state;
}

} // namespace

bool BotInbox::HasSavedState(not_null<Main::Session*> session) {
	const auto bytes = session->local().readPref<QByteArray>(kKey);
	if (bytes.isEmpty()) {
		return false;
	}
	auto in = QDataStream(bytes);
	in.setVersion(QDataStream::Qt_5_1);
	auto version = qint32();
	auto count = qint32();
	return ReadHeader(in, session->userPeerId(), version, count).pts > 0;
}

BotInbox::BotInbox(not_null<Main::Session*> session, Fn<State()> state)
: _session(session)
, _state(std::move(state))
, _timer([=] { flush(); }) {
}

void BotInbox::remove(FullMsgId id) {
	const auto i = _index.find(id);
	if (i != _index.end()) {
		_size -= int(i->second->bytes.size());
		_messages.erase(i->second);
		_index.erase(i);
	}
}

void BotInbox::store(FullMsgId id, PeerId sender, QByteArray bytes) {
	remove(id);
	if (bytes.isEmpty() || bytes.size() > kMaxEntry) {
		return;
	}
	_size += int(bytes.size());
	_messages.push_back({ id, sender, std::move(bytes) });
	_index.emplace(id, std::prev(_messages.end()));
	while (_messages.size() > kMaxMessages || _size > kMaxBytes) {
		remove(_messages.front().id);
	}
}

void BotInbox::remember(const MTPMessage &message, bool edit) {
	if (message.type() != mtpc_message) {
		return;
	}
	const auto &data = message.c_message();
	const auto id = FullMsgId(PeerFromMessage(message), IdFromMessage(message));
	if (!id.peer || !IsServerMsgId(id.msg) || (edit && !_index.contains(id))) {
		return;
	}
	if (Storable(data)) {
		auto buffer = mtpBuffer();
		message.write(buffer);
		store(id, Sender(data), QByteArray(
			reinterpret_cast<const char*>(buffer.constData()),
			buffer.size() * sizeof(mtpPrime)));
	} else {
		remove(id);
	}
	saveSoon();
}

void BotInbox::rememberSent(
		PeerId peer,
		const QString &text,
		const MTPDupdateShortSentMessage &data) {
	using Flag = MTPDmessage::Flag;
	const auto flags = Flag::f_out | Flag::f_from_id
		| (data.vmedia() ? Flag::f_media : Flag())
		| (data.ventities() ? Flag::f_entities : Flag())
		| (data.vttl_period() ? Flag::f_ttl_period : Flag());
	remember(MTP_message(
		MTP_flags(flags),
		data.vid(),
		peerToMTP(_session->userPeerId()),
		MTPint(),
		MTPstring(),
		peerToMTP(peer),
		MTPPeer(),
		MTPMessageFwdHeader(),
		MTPlong(),
		MTPlong(),
		MTPPeer(),
		MTPMessageReplyHeader(),
		data.vdate(),
		MTP_string(text),
		MTPVector<MTPTranscriptionTimestamp>(),
		data.vmedia() ? *data.vmedia() : MTPMessageMedia(),
		MTPReplyMarkup(),
		MTP_vector<MTPMessageEntity>(data.ventities().value_or_empty()),
		MTPint(),
		MTPint(),
		MTPMessageReplies(),
		MTPint(),
		MTPstring(),
		MTPlong(),
		MTPMessageReactions(),
		MTPVector<MTPRestrictionReason>(),
		MTP_int(data.vttl_period().value_or_empty()),
		MTPint(),
		MTPlong(),
		MTPFactCheck(),
		MTPint(),
		MTPlong(),
		MTPSuggestedPost(),
		MTPint(),
		MTPstring(),
		MTPRichMessage()));
}

void BotInbox::forget(PeerId peer, const QVector<MTPint> &ids) {
	if (peer) {
		for (const auto &id : ids) {
			remove({ peer, id.v });
		}
	} else {
		auto removed = base::flat_set<MsgId>();
		for (const auto &id : ids) {
			removed.emplace(id.v);
		}
		for (auto i = _messages.begin(); i != _messages.end();) {
			const auto id = (i++)->id;
			if (!peerIsChannel(id.peer) && removed.contains(id.msg)) {
				remove(id);
			}
		}
	}
	saveSoon();
}

void BotInbox::saveSoon() {
	if (!_timer.isActive()) {
		_timer.callOnce(1000);
	}
}

void BotInbox::flush() {
	_timer.cancel();
	const auto state = _state();
	if (state.pts <= 0 || state.date <= 0) {
		return;
	}
	auto bytes = QByteArray();
	auto out = QDataStream(&bytes, QIODevice::WriteOnly);
	out.setVersion(QDataStream::Qt_5_1);
	out << SerializePeerId(_session->userPeerId()) << qint32(AppVersion)
		<< qint32(state.pts) << qint32(state.date)
		<< qint32(state.qts) << qint32(state.seq);
	auto peers = base::flat_set<PeerId>();
	for (const auto &entry : _messages) {
		peers.emplace(entry.id.peer);
		if (entry.sender && entry.sender != _session->userPeerId()) {
			peers.emplace(entry.sender);
		}
	}
	const auto owner = &_session->data();
	out << qint32(peers.size());
	for (const auto id : peers) {
		Serialize::writePeer(out, owner->peer(id));
		const auto history = owner->historyLoaded(id);
		out << qint32(history ? history->inboxReadTillId().bare : 0)
			<< qint32(history ? history->unreadCount() : 0);
	}
	out << qint32(_messages.size());
	for (const auto &entry : _messages) {
		out << entry.bytes;
	}
	if (out.status() == QDataStream::Ok) {
		_session->local().writePref<QByteArray>(kKey, std::move(bytes));
	}
}

BotInbox::State BotInbox::restore() {
	const auto bytes = _session->local().readPref<QByteArray>(kKey);
	if (bytes.isEmpty()) {
		return {};
	}
	auto in = QDataStream(bytes);
	in.setVersion(QDataStream::Qt_5_1);
	auto version = qint32();
	auto count = qint32();
	const auto state = ReadHeader(in, _session->userPeerId(), version, count);
	if (!state.pts) {
		return {};
	}

	struct Dialog {
		qint32 read = 0;
		qint32 unread = 0;
		std::map<MsgId, MTPMessage> messages;
	};
	auto dialogs = std::map<PeerId, Dialog>();
	for (auto i = 0; i != count; ++i) {
		const auto peer = Serialize::readPeer(_session, version, in);
		if (!peer) {
			return {};
		}
		auto &dialog = dialogs[peer->id];
		in >> dialog.read >> dialog.unread;
	}
	in >> count;
	if (count < 0 || count > kMaxMessages) {
		return {};
	}
	for (auto i = 0; i != count; ++i) {
		auto raw = QByteArray();
		in >> raw;
		if (raw.isEmpty() || raw.size() > kMaxEntry || raw.size() % sizeof(mtpPrime)) {
			continue;
		}
		auto from = reinterpret_cast<const mtpPrime*>(raw.constData());
		const auto till = from + raw.size() / sizeof(mtpPrime);
		auto message = MTPMessage();
		if (!message.read(from, till) || from != till
			|| message.type() != mtpc_message || !Storable(message.c_message())) {
			continue;
		}
		const auto id = FullMsgId(PeerFromMessage(message), IdFromMessage(message));
		const auto j = dialogs.find(id.peer);
		if (j != dialogs.end() && IsServerMsgId(id.msg)) {
			store(id, Sender(message.c_message()), std::move(raw));
			j->second.messages.insert_or_assign(id.msg, std::move(message));
		}
	}
	if (in.status() != QDataStream::Ok || !in.atEnd()) {
		_index.clear();
		_messages.clear();
		_size = 0;
		return {};
	}
	for (const auto &[id, dialog] : dialogs) {
		if (dialog.messages.empty()) {
			continue;
		}
		const auto history = _session->data().history(id);
		history->clearFolder();
		history->setInboxReadTill(std::max(dialog.read, 0));
		auto slice = QVector<MTPMessage>();
		auto incoming = 0;
		for (auto i = dialog.messages.rbegin(); i != dialog.messages.rend(); ++i) {
			slice.push_back(i->second);
			if (i->first.bare > dialog.read && !i->second.c_message().is_out()) {
				++incoming;
			}
		}
		history->addOlderSlice(slice);
		history->setUnreadCount(std::clamp(dialog.unread, 0, incoming));
		history->markLoadedAtTop();
		history->updateChatListExistence();
	}
	return state;
}

} // namespace Api
