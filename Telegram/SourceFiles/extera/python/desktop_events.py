"""Translate the supported Telegram Desktop events to Android SDK objects."""
from collections import deque
from copy import copy
import json
import threading
import re

import _extera
import _compat as compat
import desktop_hooks as hooks
import extera_host as host

TL = compat.TLRPC


def dialog(data):
    return compat.DialogId(data.get("peer") or 0, data.get("account", 0), data.get("topic", 0))


def _event_peer(peer, data):
    obj = compat.peer_object(peer, data.get("peer_kind"))
    return getattr(TL, type(obj).__name__.replace("peer", "inputPeer"))(**vars(obj))


def _pre_request(request, peer, name):
    from client_utils import get_connections_manager
    def before(obj, *_):
        return hooks.dispatch("pre", peer.account, obj, peer, name)[1]
    return hooks.invoke(("ConnectionsManager", "sendRequest"),
                        get_connections_manager(peer.account), [request, None], before, peer)


def _values(obj):
    return (str(getattr(obj, "message", "") or ""),
            compat.entities_to_list(getattr(obj, "entities", None)))


def send(data):
    if host._safe_mode or not (host._send_hooks or host._request_hooks or hooks._methods):
        return {"strategy": "default"}
    from client_utils import get_send_messages_helper
    compat.bind_peers(data)
    peer = dialog(data)
    context = data.get("reply_context") or {}
    text = data.get("text", "")
    entities = data.get("entities") or []
    params = compat.SendMessageParams(
        peer, text, data.get("reply_to", 0), context.get("reply_media") or data.get("reply_media"),
        context, peer.account, peer.topic)
    params.entities = compat.to_entities(entities)
    params.notify = not data.get("silent", False)
    params.searchLinks = not data.get("no_webpage", False)
    params.scheduleDate = data.get("schedule_date", 0)
    helper = get_send_messages_helper(peer.account)
    hooks.invoke(("SendMessagesHelper$SendMessageParams", "<init>"), params, [],
                 lambda: None, peer)

    def send_params(value, *_):
        return hooks.dispatch("send", peer.account, value, peer)[1]

    params = hooks.invoke(("SendMessagesHelper", "sendMessage"), helper, [params], send_params, peer)
    if params is None:
        return {"strategy": "cancel"}
    request = TL.TL_messages_sendMessage(
        peer=_event_peer(peer, data), message=params.message, entities=params.entities,
        silent=not params.notify, no_webpage=not params.searchLinks,
        schedule_date=params.scheduleDate,
        reply_to=TL.TL_inputReplyToMessage(reply_to_msg_id=data.get("reply_to", 0),
                                           top_msg_id=peer.topic) if peer.topic or data.get("reply_to") else None)
    value = _pre_request(request, peer, hooks.SEND_REQUEST)
    if value is None:
        return {"strategy": "cancel"}
    # Routing, scheduling and paid-message options always belong to Qt.
    updated, tags = _values(value)
    if not updated.strip() and text.strip():
        return {"strategy": "cancel"}
    result = {}
    if updated != text or tags != entities:
        result["text"] = updated
        if tags or entities:
            result["entities"] = tags
    for name in ("silent", "no_webpage"):
        option = bool(getattr(value, name, False))
        if option != bool(data.get(name, False)):
            result[name] = option
    return dict(result, strategy="modify" if result else "default")


def typing(data):
    if host._safe_mode:
        return False
    peer = dialog(data)
    request = TL.TL_messages_setTyping(peer=_event_peer(peer, data), top_msg_id=peer.topic,
                                       action=TL.TL_sendMessageTypingAction())
    return _pre_request(request, peer, hooks.TYPING_REQUEST) is None


def post(data):
    if host._safe_mode:
        return
    peer = dialog(data)
    name = data["name"]
    error = TL.TL_error(code=data.get("code", 0), text=data["error"]) if data.get("error") else None
    response = None
    if not error:
        if name == hooks.TYPING_REQUEST:
            response = TL.TL_boolFalse() if data.get("response") == "TL_boolFalse" else TL.TL_boolTrue()
        else:
            cls = getattr(TL, data.get("response") or "TL_updates")
            response = cls(updates=compat._ArrayList(), date=data.get("date", 0),
                           id=data.get("message_id", 0))
    hooks.dispatch("post", peer.account, response, peer, name, error)


def fragment_for(peer, current, kind="ChatActivity"):
    fragment = (ProfileActivity if kind == "ProfileActivity" else ChatActivity)(kind)
    fragment.dialog_id = fragment.dialogId = peer
    fragment.currentAccount = peer.account
    fragment.userId, fragment.chatId = max(peer, 0), max(-peer, 0)
    fragment._current = current
    peer.fragment = fragment
    return fragment


class _Fragment(compat._Context):
    def getDialogId(self):
        return self.dialogId

    def getCurrentUser(self):
        return self._current if self.userId else None

    def getCurrentChat(self):
        return self._current if self.chatId else None

    def getUserId(self):
        return self.userId

    def getChatId(self):
        return self.chatId


    def getArguments(self):
        return compat._HashMap({"user_id": self.userId, "chat_id": self.chatId})

    def getClass(self):
        return self.class_

    def getCurrentAccount(self):
        return self.currentAccount


class ChatActivity(_Fragment):
    pass


class ProfileActivity(_Fragment):
    pass


def menu_context(data, kind=None, preview=False):
    context = dict(data)
    peer = dialog(data)
    current = compat.bind_peers(data)
    fragment = fragment_for(peer, current,
                            "ProfileActivity" if kind == "profile_action_menu" else "ChatActivity")
    context.update(account=peer.account, peer=peer, dialog_id=peer, dialogId=peer,
                   user=fragment.getCurrentUser(), chat=fragment.getCurrentChat(),
                   fragment=fragment, user_id=max(peer, 0), chat_id=max(-peer, 0))
    if context.get("message_id") and "message" not in context:
        context["message"] = compat.MessageObject.from_context(context, notify=not preview)
        # Attach private button data after constructor hooks, for the selected
        # action only. Other plugins can still advertise their menu entries.
        markup = context.pop("reply_markup", None)
        if not preview:
            message = context["message"] = copy(context["message"])
            message.messageOwner = copy(message.messageOwner)
            message.messageOwner.dialog_id = peer
            if markup:
                message.messageOwner.reply_markup = compat.reply_markup(markup)
    context.setdefault("message", None)
    context["message_object"] = context["message"]
    context["messageObject"] = context["message"]
    return context


def active_account(data):
    account = int(data.get("account", -1))
    if account != compat._UserConfig.selectedAccount:
        drop_updates()
    compat._UserConfig.selectedAccount = account
    if account >= 0:
        compat.bind_peers(data)


def app(event, only=None):
    if host._safe_mode:
        return
    for record in list(host._records.values()):
        if (only is None or only is record) and record.instance and record.enabled:
            try:
                compat.call_plugin(record, None, record.instance.on_app_event, event)
            except BaseException:
                hooks._problem(record.id, "on_app_event")


def screen(data):
    if host._safe_mode:
        return
    peer = dialog(data)
    current = compat.bind_peers(data)
    kind = data["screen"]
    fragment = fragment_for(peer, current, kind)
    event = data["event"]
    hooks.invoke((kind, event), fragment, [], lambda: event == "onFragmentCreate", peer)


# Only read-only incoming snapshots run here. A slow plugin must not hold
# the host dispatch lock or block Qt while reading a burst of messages.
_backlog = deque()
_backlog_lock = threading.Lock()
_worker_running = False


def drop_updates():
    with _backlog_lock:
        _backlog.clear()
        hooks.advance_generation()


def queue_update(data):
    global _worker_running
    if host._safe_mode:
        return False
    with _backlog_lock:
        if len(_backlog) >= 256:
            return False
        _backlog.append((hooks.generation(), data))
        if not _worker_running:
            _worker_running = True
            try:
                threading.Thread(target=_consume, daemon=True, name="HeartGram updates").start()
            except Exception:
                _worker_running = False
                _backlog.clear()
                raise
    return True


def _consume():
    global _worker_running
    while True:
        with _backlog_lock:
            if not _backlog:
                _worker_running = False
                return
            epoch, data = _backlog.popleft()
        scope = hooks._update_epoch.set(epoch)
        try:
            if hooks.current_generation():
                update(data)
        except BaseException:
            host.log("Invalid plugin update snapshot")
        finally:
            hooks._update_epoch.reset(scope)


def update(data):
    # These are snapshots of accepted server updates. Hooks may filter or
    # transform other plugin callbacks, never Telegram's history or pts.
    if host._safe_mode:
        return
    peer = dialog(data)
    account = peer.account
    name = data["name"]
    events = compat._ArrayList()
    removed = data.get("ids")
    if removed is not None:
        events.add(getattr(TL, name)(messages=compat._ArrayList(removed), channel_id=abs(peer)))
    else:
        message = compat.MessageObject.from_context(data)
        events.add(getattr(TL, name)(message=message.messageOwner))
    users, chats = compat._ArrayList(), compat._ArrayList()
    controller = compat._UsersRegistry(account)
    current = controller.getUserOrChat(peer) if peer else None
    if current:
        (users if peer > 0 else chats).add(current)
    container = TL.TL_updates(updates=events, users=users, chats=chats, date=data.get("date", 0))
    from client_utils import get_notification_center
    center = get_notification_center(account)

    def process(items, *_):
        for event in list(items):
            kind = type(event).__name__
            _, obj = hooks.dispatch("update", account, event, peer, kind)
            if obj is None:
                continue
            if removed is not None:
                center.postNotificationName(center.messagesDeleted, obj.messages, abs(peer))
                continue
            message.messageOwner = obj.message
            message.messageText = obj.message.message
            messages = compat._ArrayList([message])
            if "Edit" in kind:
                center.postNotificationName(center.replaceMessagesObjects, peer, messages)
            else:
                hooks.invoke(("MessagesController", "updateInterfaceWithMessages"), controller,
                             [peer, messages, False], lambda *args: None, peer)
                hooks.invoke(("MessagesController", "processNewMessages"), controller,
                             [messages, peer, False, False], lambda *args: None, peer)
                center.postNotificationName(center.didReceiveNewMessages, peer, messages, False)
        return True

    def process_all(obj, *_):
        _, obj = hooks.dispatch("updates", account, obj, peer, "TL_updates")
        if obj is not None:
            return hooks.invoke(("MessagesController", "processUpdateArray"), controller,
                                [obj.updates, users, chats, False, obj.date], process, peer)

    hooks.invoke(("MessagesController", "processUpdates"), controller,
                 [container, False], process_all, peer)


def _reply(plugin, peer, callback, response=None, error=None):
    if callback is None:
        return
    record = hooks._owner(plugin)
    if record:
        try:
            fn = callback if callable(callback) else callback.run
            compat.call_plugin(record, peer, fn, response, error)
        except BaseException:
            hooks._problem(plugin.id, "request callback")


def _request_data(request, name):
    if name == "TL_contacts_resolveUsername":
        username = str(request.username or "").strip().lstrip("@")
        if re.fullmatch(r"[a-zA-Z0-9_]{1,32}", username):
            return {"username": username}
    elif name == "TL_messages_getStickerSet":
        value = request.stickerset
        short = getattr(value, "short_name", None)
        if short and re.fullmatch(r"[a-zA-Z0-9_]{1,64}", str(short)):
            return {"short_name": str(short)}
        set_id = int(getattr(value, "id", None) or 0)
        if set_id:
            return {"set_id": str(set_id), "access_hash": str(int(value.access_hash or 0))}
    return None


def request_async(request, callback, account=None, *, avatar_id=None):
    """Only native, read-only adapters. No serialization of arbitrary TL objects."""
    origin = compat._invocation.get()
    if not origin or not hooks._active(origin[0].id, origin[1]):
        return 0
    _, plugin, source = origin
    account = compat.current_account(account)
    peer = (source if source is not None and source.account == account
            else compat.DialogId(0, account))

    def fail(reason):
        _reply(plugin, peer, callback, error=TL.TL_error(code=-1, text=reason))
        return 0

    if account is not None and account < 0:
        return fail("DESKTOP_ACCOUNT_UNAVAILABLE")
    if len(hooks._pending) >= 128:
        return fail("DESKTOP_REQUEST_LIMIT")
    if avatar_id is not None:
        name, fields = "desktop_avatar", {"peer": int(avatar_id)}
    else:
        name = type(request).__name__
        if name not in hooks.READ_REQUESTS:
            hooks._unsupported(plugin.id, name)
            return fail("DESKTOP_REQUEST_UNSUPPORTED")
        request = _pre_request(request, peer, name)
        if request is None:
            return fail("DESKTOP_REQUEST_CANCELLED")
        try:
            fields = _request_data(request, name) if type(request).__name__ == name else None
        except (ValueError, TypeError, AttributeError, OverflowError):
            fields = None
        if not fields:
            return fail("DESKTOP_REQUEST_INVALID")
    if not hooks._owner(plugin):
        return 0
    token = next(hooks._sequence)
    key = str(token)
    hooks._pending[key] = (plugin, callback, peer, name)
    try:
        _extera.send_request(json.dumps(dict(fields, token=key, name=name,
                                             account=-1 if account is None else account)))
        _extera.run_on_main(lambda: request_callback({"token": key, "error": "DESKTOP_TIMEOUT",
                                                       "code": -1}), 30000)
        return token
    except Exception:
        if hooks._pending.pop(key, None):
            return fail("DESKTOP_REQUEST_UNAVAILABLE")
        return 0


def request_pending(data):
    entry = hooks._pending.get(str(data["token"]))
    return bool(entry and hooks._owner(entry[0]))


def _response(name, data, account):
    if name == "desktop_avatar":
        return data.get("path")
    if name == "TL_contacts_resolveUsername":
        peer = int(data["peer"])
        current = compat.bind_peers(dict(data, account=account))
        return TL.TL_contacts_resolvedPeer(
            peer=compat.peer_object(peer, data.get("peer_kind")),
            users=compat._ArrayList([current] if peer > 0 else []),
            chats=compat._ArrayList([current] if peer < 0 else []))
    info = TL.TL_stickerSet(id=int(data["set_id"]), title=data["title"],
                            access_hash=int(data["access_hash"]), short_name=data["short_name"],
                            count=data.get("count", 0))
    docs = compat._ArrayList(TL.TL_document(id=int(i)) for i in data.get("documents", []))
    return TL.TL_messages_stickerSet(set=info, documents=docs)


def request_callback(data):
    entry = hooks._pending.pop(str(data["token"]), None)
    if not entry or not hooks._owner(entry[0]):
        return False
    plugin, callback, peer, name = entry
    account = data.get("account", peer.account)
    if peer.account is not None and account != peer.account:
        _reply(plugin, peer, callback, error=TL.TL_error(code=-1, text="DESKTOP_ACCOUNT_CHANGED"))
        return False
    if peer.account is None:
        peer = compat.DialogId(peer, account, peer.topic)
    response = error = None
    if data.get("error"):
        error = TL.TL_error(code=data.get("code", -1), text=str(data["error"]))
    else:
        try:
            response = _response(name, data, account)
        except (TypeError, ValueError, KeyError):
            error = TL.TL_error(code=-1, text="DESKTOP_RESPONSE_INVALID")
    if name != "desktop_avatar":
        strategy, response = hooks.dispatch("post", account, response, peer, name, error)
        if strategy == "cancel":
            error = TL.TL_error(code=-1, text="DESKTOP_REQUEST_CANCELLED")
    _reply(plugin, peer, callback, response, error)
    return True
