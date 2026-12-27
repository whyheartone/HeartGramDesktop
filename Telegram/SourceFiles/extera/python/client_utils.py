import threading
import time
from typing import Any, Callable, Optional

import _compat
import _extera

from android_utils import run_on_ui_thread, log  # noqa: F401


class RequestCallback:
    """Callback for send_request: a plain function or an object with run()."""

    def __init__(self, fn=None):
        self._fn = fn

    def run(self, response=None, error=None):
        if self._fn:
            return self._fn(response, error)

    def __call__(self, response=None, error=None):
        return self.run(response, error)


PLUGINS_QUEUE = "pluginsQueue"
GLOBAL_QUEUE = "globalQueue"
STAGE_QUEUE = "stageQueue"
EXTERNAL_NETWORK_QUEUE = "externalNetworkQueue"


# Queues

def run_on_queue(fn: Callable, queue_name: str = PLUGINS_QUEUE, delay: int = 0,
                 delay_ms=None, *, queue=None):
    delay = max(0, int((delay if delay_ms is None else delay_ms) or 0))

    callback = _compat.bind_callback(fn)

    def runner():
        if delay:
            time.sleep(delay / 1000)
        try:
            callback()
        except Exception as e:
            _extera.log(f"run_on_queue task failed: {e}")
    threading.Thread(target=runner, daemon=True).start()


run_on_queue_named = run_on_queue


def get_queue_by_name(queue_name: str):
    return _compat.Stub(queue_name)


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


def send_message(params: Any, parse_mode: Optional[str] = None,
                 on_sent: Optional[Callable] = None, account=None):
    # The Android SDK's third positional argument is the account index.
    if isinstance(on_sent, int) and account is None:
        account = on_sent
    get = params.get if isinstance(params, dict) else lambda key: getattr(params, key, None)
    peer = get("peer")
    reply = _reply_id(get("replyToMsg"))
    topic = _reply_id(get("replyToTopMsg"))
    if account is None:
        account = get("account")
    text = get("message") or ""
    entities = get("entities")
    path = get("path") or get("file_path")
    if path:
        return _compat.send_file(
            peer, path, reply, bool(get("document") or get("high_quality")),
            get("caption") or text, parse_mode, entities, account, topic)
    return _compat.send(peer, text or get("caption"), parse_mode, reply, entities, account, topic)


def get_reply_media(params: Any):
    """Desktop only: the media of the replied message as a dict with
    type (photo, sticker_static, sticker_animated, sticker_video, gif, video,
    document), path (downloaded file), mime, w, h, duration_ms. None when the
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
    target = _argument(peer_id, peer, "peer_id", "peer")
    _compat.send(target, text, parse_mode, _reply_id(replyToMsg),
                 kwargs.get("entities"), account, _reply_id(replyToTopMsg))


def send_photo(peer_id=None, path=None, caption=None, high_quality=False,
               parse_mode=None, replyToMsg=None, account=None, *, peer=None,
               file_path=None, replyToTopMsg=None, **kwargs):
    target = _argument(peer_id, peer, "peer_id", "peer")
    path = _argument(path, file_path, "path", "file_path")
    _compat.send_file(target, path, _reply_id(replyToMsg), bool(high_quality),
                      caption, parse_mode, kwargs.get("entities"), account,
                      _reply_id(replyToTopMsg))


def send_document(peer_id=None, path=None, caption=None, parse_mode=None,
                  replyToMsg=None, account=None, replyToTopMsg=None, **kwargs):
    send_photo(peer_id, path, caption, True, parse_mode, replyToMsg, account,
               replyToTopMsg=replyToTopMsg, **kwargs)


send_video = send_document
send_audio = send_document


class AccountClient:
    """Bind the supported outgoing helpers to one desktop account."""

    def __init__(self, account=None):
        self.account = account

    def __call__(self, account=None):
        return AccountClient(account)

    def send_message(self, params, parse_mode=None):
        return send_message(params, parse_mode, account=self.account)

    def send_text(self, *args, **kwargs):
        return send_text(*args, account=self.account, **kwargs)

    def send_photo(self, *args, **kwargs):
        return send_photo(*args, account=self.account, **kwargs)

    def send_document(self, *args, **kwargs):
        return send_document(*args, account=self.account, **kwargs)

    send_video = send_document
    send_audio = send_document
    run_on_queue = staticmethod(run_on_queue)


def get_client(account=None):
    return AccountClient(account)


def edit_message(message_object, text, parse_mode=None, **kwargs):
    _extera.log("edit_message is not available on desktop yet")


def send_request(request: Any, callback: Optional[Callable] = None):
    _extera.log("send_request is not available on desktop yet")
    return 0


# Controllers

def get_last_fragment():
    return _compat._Context("fragment")


def get_account_instance():
    return _compat.Stub("AccountInstance")


def get_messages_controller():
    return _compat.Stub("MessagesController")


def get_contacts_controller():
    return _compat.Stub("ContactsController")


def get_media_data_controller():
    return _compat.Stub("MediaDataController")


def get_notification_center():
    return _compat.Stub("NotificationCenter")


def get_locale_controller():
    return _compat.Stub("LocaleController")


def get_user_config():
    return _compat.Stub("UserConfig")


def get_connections_manager():
    return _compat.Stub("ConnectionsManager")


class _SendMessagesHelper:
    """SendMessagesHelper.sendMessage(params) of the Android client."""

    def sendMessage(self, params, *args, **kwargs):
        send_message(params)

    def getInstance(self, *args):
        return self

    def __getattr__(self, name):
        if name.startswith("__") and name.endswith("__"):
            raise AttributeError(name)
        return _compat.Stub("SendMessagesHelper." + name)


_send_messages_helper = _SendMessagesHelper()


def get_send_messages_helper():
    return _send_messages_helper


def get_file_loader():
    return _compat._FileLoader


def get_messages_storage():
    return _compat.Stub("MessagesStorage")


def get_current_dialog_id() -> int:
    return int(_extera.current_peer())


class NotificationCenterDelegate:
    def didReceivedNotification(self, id, account, args):
        pass


def __getattr__(name):
    # Any SDK name a plugin imports resolves to a harmless stand-in, so one
    # missing helper does not stop the whole plugin from loading.
    if name.startswith("__") and name.endswith("__"):
        raise AttributeError(name)
    return _compat.Stub(__name__ + "." + name)
