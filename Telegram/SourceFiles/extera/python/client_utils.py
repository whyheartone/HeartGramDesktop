from contextlib import contextmanager
import heapq
from itertools import count
import threading
import time
from typing import Any, Callable, Optional

import _compat
import _extera
import desktop_hooks as _hooks

from android_utils import run_on_ui_thread, log  # noqa: F401


def get_hook_account():
    return _compat.hook_account()


def get_selected_account():
    return _compat._UserConfig.selectedAccount


@contextmanager
def hook_scope(account):
    token = _compat._scoped_account.set(int(account) if account is not None else None)
    try:
        yield
    finally:
        _compat._scoped_account.reset(token)


account_scope = hook_scope


class RequestCallback:
    """Callback for send_request: a plain function or an object with run()."""

    def __init__(self, fn=None, account=None):
        self._account = _compat.current_account(account)
        self._fn = fn
        if fn is not None and _compat._invocation.get():
            with hook_scope(self._account):
                self._fn = _compat.bind_callback(fn)

    def run(self, response=None, error=None):
        if self._fn:
            with hook_scope(_compat.current_account(self._account)):
                return self._fn(response, error)

    def __call__(self, response=None, error=None):
        return self.run(response, error)


PLUGINS_QUEUE = "pluginsQueue"
GLOBAL_QUEUE = "globalQueue"
STAGE_QUEUE = "stageQueue"
EXTERNAL_NETWORK_QUEUE = "externalNetworkQueue"


# Queues

class _DispatchQueue:
    """One lazy serial worker per SDK queue. Delayed jobs never block ready jobs."""

    def __init__(self, name):
        self.name = name
        self._pending = []
        self._wake = threading.Condition()
        self._sequence = count()
        self._running = False

    def postRunnable(self, fn, delay=0):
        callback = _compat.bind_callback(fn)
        key = _compat.callback_key(fn)
        origin = _compat._invocation.get()
        owner = origin[0].id if origin else None
        due = time.monotonic() + min(max(0, int(delay or 0)), 2147483647) / 1000
        with self._wake:
            if len(self._pending) >= 1024:
                raise RuntimeError(f"{self.name} is full")
            heapq.heappush(self._pending, (due, next(self._sequence), owner, key, callback))
            if not self._running:
                self._running = True
                try:
                    threading.Thread(target=self._consume, daemon=True, name=self.name).start()
                except Exception:
                    self._running = False
                    self._pending.clear()
                    raise
            self._wake.notify()
        return True

    def cancelRunnable(self, fn):
        key = _compat.callback_key(fn)
        self._remove(lambda entry: entry[3] == key)

    def _remove(self, matches):
        with self._wake:
            self._pending = [item for item in self._pending if not matches(item)]
            heapq.heapify(self._pending)
            self._wake.notify()

    def _consume(self):
        while True:
            with self._wake:
                if not self._pending:
                    self._running = False
                    return
                wait = self._pending[0][0] - time.monotonic()
                if wait > 0:
                    self._wake.wait(wait)
                    continue
                callback = heapq.heappop(self._pending)[-1]
            try:
                callback()
            except BaseException as e:
                _extera.log(f"{self.name} task failed: {e}")
            finally:
                del callback


_queues = {key: _DispatchQueue(key) for key in
           (PLUGINS_QUEUE, GLOBAL_QUEUE, STAGE_QUEUE, EXTERNAL_NETWORK_QUEUE)}


def _cancel_tasks(plugin_id):
    for queue in _queues.values():
        queue._remove(lambda item: item[2] == plugin_id)


def get_queue_by_name(queue_name: str):
    if isinstance(queue_name, _DispatchQueue):
        return queue_name
    return _queues.get(queue_name, _queues[PLUGINS_QUEUE])


def run_on_queue(fn: Callable, queue_name: str = PLUGINS_QUEUE, delay: int = 0,
                 delay_ms=None, *, queue=None):
    target = get_queue_by_name(queue or queue_name)
    target.postRunnable(fn, delay if delay_ms is None else delay_ms)


run_on_queue_named = run_on_queue


# Sending

def _reply_id(value):
    if value is None:
        return 0
    if isinstance(value, int):
        return value
    if isinstance(value, dict):
        return int(value.get("id") or 0)
    getter = getattr(value, "getId", None)
    return int((getter() if callable(getter) else getattr(value, "id", 0)) or 0)


def _check_ttl(ttl):
    if ttl:
        raise ValueError("self-destructing plugin messages are not supported on Desktop")


def send_message(params: Any, parse_mode: Optional[str] = None,
                 on_sent: Optional[Callable] = None, account=None):
    # The Android SDK's third positional argument is the account index.
    if isinstance(on_sent, int) and account is None:
        account = on_sent
    get = params.get if isinstance(params, dict) else lambda key: getattr(params, key, None)
    peer = get("peer")
    if peer is None:
        peer = get("peer_id")
    reply = _reply_id(get("replyToMsg"))
    topic = _reply_id(get("replyToTopMsg"))
    if account is None:
        account = get("account")
    text = get("message") or ""
    entities = get("entities")
    path = get("path") or get("file_path")
    _check_ttl(get("ttl"))
    silent = get("notify") is not None and not get("notify")
    schedule = get("scheduleDate")
    if path:
        return _compat.send_file(
            peer, path, reply, bool(get("document") or get("high_quality") or get("sendingHighQuality")),
            get("caption") or text, parse_mode, entities, account, topic,
            silent=silent, spoiler=bool(get("hasMediaSpoilers")), schedule=schedule)
    return _compat.send(peer, text or get("caption"), parse_mode, reply, entities, account, topic,
                        silent=silent, hide_preview=get("searchLinks") is False, schedule=schedule)


def get_reply_media(params: Any):
    """Desktop only: the media of the replied message as a dict with
    type (photo, sticker_static, sticker_animated, sticker_video, gif, video,
    round_video, voice, audio, document), path (downloaded file), mime, w, h, duration_ms. None when the
    reply has no media or the hook was not given a reply."""
    info = getattr(params, "reply_media", None)
    if not info:
        return None
    # The client writes the file as soon as the download finishes.
    import os
    path = info.get("path")
    # The native downloader publishes the file on the UI thread. Waiting
    # inside a synchronous hook would prevent the download from finishing.
    if path and threading.current_thread() is not threading.main_thread():
        deadline = time.monotonic() + 30
        while not os.path.isfile(path) and time.monotonic() < deadline:
            time.sleep(0.1)
    return info


def is_desktop() -> bool:
    return True


def _argument(value, alias, name, alias_name):
    if value is not None and alias is not None:
        raise TypeError(f"pass {name} or {alias_name}, not both")
    if value is None and alias is None:
        raise TypeError(f"missing required argument: {name}")
    return alias if value is None else value


def send_text(peer_id=None, text=None, replyToMsg=None, parse_mode=None,
              account=None, *, peer=None, replyToTopMsg=None, **kwargs):
    # Older desktop callers passed (peer, text, parse_mode, reply).
    if isinstance(replyToMsg, str) and replyToMsg.lower() in ("html", "markdown"):
        replyToMsg, parse_mode = parse_mode, replyToMsg
    elif replyToMsg is None and parse_mode is not None and not isinstance(parse_mode, str):
        replyToMsg, parse_mode = parse_mode, None
    _check_ttl(kwargs.get("ttl"))
    target = _argument(peer_id, peer, "peer_id", "peer")
    _compat.send(target, text, parse_mode, _reply_id(replyToMsg),
                 kwargs.get("entities"), account, _reply_id(replyToTopMsg),
                 silent=not kwargs.get("notify", True), hide_preview=kwargs.get("searchLinks") is False,
                 schedule=kwargs.get("scheduleDate"))


def send_photo(peer_id=None, path=None, caption=None, high_quality=False,
               parse_mode=None, replyToMsg=None, account=None, *, peer=None,
               file_path=None, replyToTopMsg=None, **kwargs):
    _check_ttl(kwargs.get("ttl"))
    target = _argument(peer_id, peer, "peer_id", "peer")
    path = _argument(path, file_path, "path", "file_path")
    _compat.send_file(target, path, _reply_id(replyToMsg), bool(high_quality),
                      caption, parse_mode, kwargs.get("entities"), account,
                      _reply_id(replyToTopMsg), silent=not kwargs.get("notify", True),
                      spoiler=kwargs.get("hasMediaSpoilers", False), schedule=kwargs.get("scheduleDate"))


def send_document(peer_id=None, path=None, caption=None, parse_mode=None,
                  replyToMsg=None, account=None, replyToTopMsg=None, **kwargs):
    send_photo(peer_id, path, caption, True, parse_mode, replyToMsg, account,
               replyToTopMsg=replyToTopMsg, **kwargs)


def send_video(peer_id=None, path=None, caption=None, parse_mode=None,
               replyToMsg=None, account=None, replyToTopMsg=None, **kwargs):
    # Telegram Desktop prepares videos via its media path, not force-file mode.
    send_photo(peer_id, path, caption, False, parse_mode, replyToMsg, account,
               replyToTopMsg=replyToTopMsg, **kwargs)


send_audio = send_document


class AccountClient:
    """A pinned account, or an account resolved in the current plugin scope."""

    def __init__(self, account=None):
        # A cached client created on load follows the current hook. One
        # captured inside a hook also keeps that account on a plain thread.
        self._account = int(account) if account is not None else _compat.hook_account()

    @property
    def account(self):
        return _compat.current_account(self._account)

    def __call__(self, account=None):
        return AccountClient(account)

    def get_account_instance(self):
        return get_account_instance(self.account)

    def get_last_fragment(self):
        return get_last_fragment()

    def get_messages_controller(self):
        return get_messages_controller(self.account)

    def get_contacts_controller(self):
        return get_contacts_controller(self.account)

    def get_media_data_controller(self):
        return get_media_data_controller(self.account)

    def get_messages_storage(self):
        return get_messages_storage(self.account)

    def get_user_config(self):
        return get_user_config(self.account)

    def get_connections_manager(self):
        return get_connections_manager(self.account)

    def get_notification_center(self):
        return get_notification_center(self.account)

    def get_send_messages_helper(self):
        return get_send_messages_helper(self.account)

    def get_file_loader(self):
        return get_file_loader(self.account)

    def send_request(self, request, callback=None, **options):
        return send_request(request, callback, account=self.account, **options)

    def send_message(self, params, parse_mode=None):
        return send_message(params, parse_mode, account=self.account)

    def send_text(self, *args, **kwargs):
        return send_text(*args, account=self.account, **kwargs)

    def send_photo(self, *args, **kwargs):
        return send_photo(*args, account=self.account, **kwargs)

    def send_document(self, *args, **kwargs):
        return send_document(*args, account=self.account, **kwargs)

    def send_video(self, *args, **kwargs):
        return send_video(*args, account=self.account, **kwargs)

    send_audio = send_document

    def run_on_queue(self, fn, queue=PLUGINS_QUEUE, delay=0, delay_ms=None):
        with hook_scope(self.account):
            return run_on_queue(fn, queue, delay, delay_ms)

    currentAccount = property(lambda self: self.account)
    getMessagesController = get_messages_controller
    getSendMessagesHelper = get_send_messages_helper
    getConnectionsManager = get_connections_manager
    getNotificationCenter = get_notification_center
    getFileLoader = get_file_loader
    getUserConfig = get_user_config


def get_client(account=None):
    return AccountClient(account)


def edit_message(message_object, text, parse_mode=None, **kwargs):
    _extera.log("edit_message is not available on desktop yet")


def send_request(request: Any, callback: Optional[Callable] = None, account=None, **options):
    from desktop_events import request_async
    return request_async(request, callback if callback is not None else options.get("fn"), account)


def get_last_fragment():
    from desktop_events import fragment_for
    peer = _compat.current_dialog()
    if peer is not None:
        fragment = getattr(peer, "fragment", None)
        if fragment:
            return fragment
        return fragment_for(peer, _compat._known_users.get((peer.account, int(peer))))
    return _compat._Context("fragment")


def get_account_instance(account=None):
    return get_client(_compat.current_account(account))


def get_messages_controller(account=None):
    return _compat._UsersRegistry(account)


def get_contacts_controller(account=None):
    return _compat.Stub("ContactsController")


def get_media_data_controller(account=None):
    return _compat.Stub("MediaDataController")


class NotificationCenter:
    didReceiveNewMessages = 1
    messagesDeleted = 2
    replaceMessagesObjects = 3

    def __init__(self, account=None):
        self.currentAccount = _compat.current_account(account)

    @classmethod
    def getInstance(cls, account=None):
        return cls(account)

    @classmethod
    def getGlobalInstance(cls):
        return cls(-1)

    def addObserver(self, observer, event):
        origin = _compat._invocation.get()
        if not origin or not _hooks._active(origin[0].id, origin[1]):
            return
        key = (self.currentAccount, int(event), _compat.callback_key(observer))
        if key not in _hooks._observers:
            _hooks._observers[key] = (origin[1], observer)
            _hooks.refresh()

    def removeObserver(self, observer, event):
        key = (self.currentAccount, int(event), _compat.callback_key(observer))
        if _hooks._observers.pop(key, None) is not None:
            _hooks.refresh()

    def postNotificationName(self, event, *args):
        account = self.currentAccount
        dialog = args[0] if args and isinstance(args[0], _compat.DialogId) else _compat.current_dialog()
        if dialog is None:
            dialog = _compat.DialogId(0, account)

        def post(name, values):
            for key, entry in list(_hooks._observers.items()):
                plugin, target = entry
                if (key[0] not in (None, -1, account) or key[1] != name
                        or _hooks._observers.get(key) is not entry):
                    continue
                record = _hooks._owner(plugin)
                if record:
                    try:
                        fn = getattr(target, "didReceivedNotification", target)
                        _compat.call_plugin(record, dialog, fn, name, account, values)
                    except BaseException:
                        _hooks._problem(plugin.id, "notification")

        return _hooks.invoke(("NotificationCenter", "postNotificationName"), self,
                             [event, _compat._ArrayList(args)], post, dialog)


def get_notification_center(account=None):
    return NotificationCenter(account)


def get_locale_controller():
    return _compat.Stub("LocaleController")


def get_user_config(account=None):
    return _compat._UserConfig(account)


class ConnectionsManager:
    def __init__(self, account=None):
        self.currentAccount = _compat.current_account(account)

    @classmethod
    def getInstance(cls, account=None):
        return cls(account)

    def sendRequest(self, request, callback=None, *options):
        return send_request(request, callback, self.currentAccount)

    def cancelRequest(self, token, *args):
        origin = _compat._invocation.get()
        entry = _hooks._pending.get(str(token))
        if (origin and entry and entry[0] is origin[1]
                and entry[2].account == self.currentAccount):
            _hooks._pending.pop(str(token), None)


def get_connections_manager(account=None):
    return ConnectionsManager(account)


class _SendMessagesHelper:
    """SendMessagesHelper.sendMessage(params) of the Android client."""

    SendMessageParams = _compat.SendMessageParams

    def __init__(self, account=None):
        self.currentAccount = _compat.current_account(account)

    def sendMessage(self, params, *args, **kwargs):
        send_message(params, account=self.currentAccount)

    @classmethod
    def getInstance(cls, account=None):
        return cls(account)

    def __getattr__(self, name):
        if name.startswith("__") and name.endswith("__"):
            raise AttributeError(name)
        return _compat.Stub("SendMessagesHelper." + name)


def get_send_messages_helper(account=None):
    return _SendMessagesHelper(account)


def get_file_loader(account=None):
    return _compat._FileLoader


def get_messages_storage(account=None):
    return _compat.Stub("MessagesStorage")


def get_current_dialog_id() -> int:
    dialog = _compat.current_dialog()
    return int(dialog if dialog is not None else _extera.current_peer())


class NotificationCenterDelegate:
    def didReceivedNotification(self, id, account, args):
        pass


def __getattr__(name):
    # Any SDK name a plugin imports resolves to a harmless stand-in, so one
    # missing helper does not stop the whole plugin from loading.
    if name.startswith("__") and name.endswith("__"):
        raise AttributeError(name)
    return _compat.Stub(__name__ + "." + name)
