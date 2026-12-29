#pragma once

#include <QtCore/QJsonArray>
#include <QtCore/QJsonValue>
#include <QtCore/QJsonObject>

namespace Main {
class Session;
} // namespace Main
class HistoryItem;
class PeerData;
namespace Api {
struct MessageToSend;
} // namespace Api

namespace Extera::Plugins {

// Shared with python/desktop_hooks.py. Generation changes invalidate queued
// snapshots when the set of listeners changes.
enum class Event : uint32 {
	Send = 1,
	Incoming = 2,
	Menus = 4,
	SendPost = 8,
	Typing = 16,
	Screens = 32,
	App = 64,
};

[[nodiscard]] uint64 Subscription(Event event);

struct MenuItem {
	QString id;
	QString token;
	QString text;
};

void Start();
void Shutdown();

[[nodiscard]] bool Available();
[[nodiscard]] bool Started();
[[nodiscard]] QString RuntimeError();

[[nodiscard]] QJsonValue Call(
	const QString &method,
	const QJsonObject &args = QJsonObject());

[[nodiscard]] bool Bypassing();
// Returns true if a plugin consumed the outgoing message.
[[nodiscard]] bool OnSendMessage(Api::MessageToSend &message);
[[nodiscard]] bool CancelTyping(not_null<PeerData*> peer, int64 topic);
void RequestFinished(
	uint64 subscription,
	not_null<PeerData*> peer,
	bool typing,
	const QString &error = {},
	int code = 0,
	const QString &response = {},
	int messageId = 0,
	int date = 0);
void NotifyMessage(not_null<HistoryItem*> item, bool edited);
void NotifyDeleted(not_null<Main::Session*> session, PeerData *channel, QJsonArray ids);
void NotifyScreen(not_null<PeerData*> peer, bool profile, bool opening);

[[nodiscard]] std::vector<MenuItem> MenuItems(
	const QString &type,
	const QJsonObject &context);
void ClickMenuItem(const MenuItem &item, QJsonObject context);

[[nodiscard]] int64 DialogId(not_null<PeerData*> peer);
[[nodiscard]] QJsonObject ChatMenuContext(not_null<PeerData*> peer);
[[nodiscard]] QJsonObject MenuContext(
	not_null<HistoryItem*> item,
	bool exportFile = true);
[[nodiscard]] bool IsTrustedSource(not_null<PeerData*> peer);
// Files a plugin sent as a GIF are not added to the saved GIFs.
[[nodiscard]] bool SentByPlugin(const QString &filename);

[[nodiscard]] rpl::producer<> listChanges();
[[nodiscard]] rpl::producer<QString> settingsChanges();
void notifyListChanged();

} // namespace Extera::Plugins
