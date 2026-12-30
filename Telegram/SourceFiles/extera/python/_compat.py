import base64
from contextvars import ContextVar, copy_context
import importlib.abc
import importlib.machinery
import importlib.util
import inspect
import json
import os
import re
import sys
import threading

import _extera
import _media


# Stub

class Stub:
    def __init__(self, name="stub"):
        object.__setattr__(self, "_name", name)

    def __getattr__(self, item):
        if item.startswith("__") and item.endswith("__"):
            raise AttributeError(item)
        return Stub(self._name + "." + item)

    def __setattr__(self, key, value):
        object.__setattr__(self, key, value)

    def __call__(self, *args, **kwargs):
        return Stub(self._name + "()")

    def __bool__(self):
        return True

    def __iter__(self):
        return iter(())

    def __len__(self):
        return 0

    def __int__(self):
        return 0

    def __float__(self):
        return 0.0

    def __index__(self):
        return 0

    def _zero(self, *args):
        return 0

    __add__ = __radd__ = __sub__ = __rsub__ = _zero
    __mul__ = __rmul__ = __truediv__ = __rtruediv__ = _zero
    __floordiv__ = __rfloordiv__ = __mod__ = __rmod__ = _zero
    __lt__ = __le__ = __gt__ = __ge__ = lambda self, other: False

    def __str__(self):
        return ""

    def __repr__(self):
        return f"<stub {self._name}>"

    def __eq__(self, other):
        return isinstance(other, Stub)

    def __hash__(self):
        return hash(self._name)

    def __mro_entries__(self, bases):
        return (object,)

    def __or__(self, other):
        return Stub(self._name + "|")

    def __ror__(self, other):
        return Stub("|" + self._name)

    def __getitem__(self, item):
        return Stub(self._name + "[]")

    def __enter__(self):
        return self

    def __exit__(self, *args):
        return False

    def __contains__(self, item):
        return False


# Shims

def _open_url(url):
    _extera.open_url(str(url))
    return True


class _Toast:
    LENGTH_SHORT = 0
    LENGTH_LONG = 1

    def __init__(self, text):
        self._text = str(text)

    @staticmethod
    def makeText(context, text, duration=0):
        return _Toast(text)

    def show(self):
        _extera.toast(self._text)


class _Uri:
    def __init__(self, value):
        self._value = str(value)

    @staticmethod
    def parse(value):
        return _Uri(value)

    def toString(self):
        return self._value

    def __str__(self):
        return self._value


class _Intent(Stub):
    ACTION_VIEW = "android.intent.action.VIEW"
    ACTION_SEND = "android.intent.action.SEND"
    FLAG_ACTIVITY_NEW_TASK = 0x10000000

    def __init__(self, action=None, uri=None, *args):
        Stub.__init__(self, "Intent")
        object.__setattr__(self, "action", action)
        object.__setattr__(self, "uri", uri)

    def addFlags(self, flags):
        return self

    def setData(self, uri):
        object.__setattr__(self, "uri", uri)
        return self


class _ClipData:
    @staticmethod
    def newPlainText(label, text):
        clip = _ClipData()
        clip.text = str(text)
        return clip


class _ClipboardManager:
    # Desktop exposes only plain text writes. No system clipboard reads.
    def setPrimaryClip(self, clip):
        if not isinstance(clip, _ClipData):
            raise TypeError("expected ClipData.newPlainText(label, text)")
        _extera.copy(clip.text)


class _Context(Stub):
    CLIPBOARD_SERVICE = "clipboard"

    def getSystemService(self, name):
        if name == self.CLIPBOARD_SERVICE:
            return _ClipboardManager()
        return Stub("Context.getSystemService()")

    def getDialogId(self):
        return current_dialog() or 0

    def getCurrentAccount(self):
        return current_account() or 0

    def startActivity(self, intent, *args):
        uri = getattr(intent, "uri", None)
        if uri is not None:
            _open_url(uri)

    def getParentActivity(self):
        return self


class _Browser:
    @staticmethod
    def openUrl(context, url, *args):
        return _open_url(url)


class _ApplicationLoader:
    applicationContext = _Context("applicationContext")

    @staticmethod
    def getFilesDirFixed():
        result = _files_dir()
        result.mkdirs()
        return result

    getCacheDirFixed = getFilesDirFixed


class _LaunchActivity:
    instance = _Context("LaunchActivity")


class _AndroidUtilities(Stub):
    @staticmethod
    def addToClipboard(text):
        _extera.copy(str(text))
        return True

    @staticmethod
    def runOnUIThread(runnable, delay=0):
        from android_utils import run_on_ui_thread
        run_on_ui_thread(runnable, delay)

    @staticmethod
    def cancelRunOnUIThread(runnable):
        from android_utils import cancel_run_on_ui_thread
        cancel_run_on_ui_thread(runnable)

    @staticmethod
    def dp(value):
        return int(value)


class _JavaLocale:
    def __init__(self, language, country=""):
        self._language = language
        self._country = country

    @staticmethod
    def getDefault():
        import locale
        code = ""
        try:
            code = (locale.getlocale()[0] or locale.getdefaultlocale()[0] or "")
        except Exception:
            code = ""
        language, _, country = code.replace("-", "_").partition("_")
        return _JavaLocale((language or "en")[:2].lower(), country[:2].upper())

    def getLanguage(self):
        return self._language

    def getCountry(self):
        return self._country

    def toString(self):
        return self._language + ("_" + self._country if self._country else "")

    def getDisplayLanguage(self):
        return self._language


class _BuildVars:
    BUILD_VERSION = 6100
    BUILD_VERSION_STRING = "12.3.0"
    APP_ID = 4
    DEBUG_VERSION = False
    DEBUG_PRIVATE_VERSION = False
    LOGS_ENABLED = False
    STANDALONE_APP = True
    CHECK_UPDATES = False


class _PluginsController:
    @staticmethod
    def getInstance():
        import extera_host
        controller = Stub("PluginsController")
        object.__setattr__(controller, "pluginsDir", _File(extera_host.PLUGINS_DIR))
        return controller


class _LocaleController(Stub):
    @staticmethod
    def getString(*args):
        for value in args:
            if isinstance(value, str):
                return value
        return ""

    @staticmethod
    def formatString(*args):
        return ""


def _dynamic_proxy(*interfaces):
    return object


# Media: the replied message as the Android plugins see it. The client puts
# the file at reply_media["path"] once it is downloaded.

class _TLObject:
    def getClass(self):
        from desktop_hooks import JavaClass
        return JavaClass("org.telegram.tgnet.TLRPC$" + type(self).__name__)

    def __init__(self, **values):
        self.__dict__.update(values)

    def __getattr__(self, item):
        if item.startswith("__") and item.endswith("__"):
            raise AttributeError(item)
        return None


class _TLRPCNamespace:
    def __getattr__(self, item):
        if item.startswith("__") and item.endswith("__"):
            raise AttributeError(item)
        parent = {"TL_message": "Message", "TL_photo": "Photo", "TL_document": "Document",
                  "TL_user": "User", "TL_channel": "Chat", "TL_chat": "Chat",
                  "TL_userEmpty": "User", "TL_peerChat": "Peer", "TL_peerChannel": "Peer",
                  "TL_peerUser": "Peer"}.get(item)
        if item.startswith("TL_messageEntity"):
            parent = "MessageEntity"
        elif item.startswith("TL_messageMedia"):
            parent = "MessageMedia"
        elif item in ("TL_replyKeyboardMarkup", "TL_replyInlineMarkup"):
            parent = "ReplyMarkup"
        elif item.startswith("TL_inlineButtonType"):
            parent = "InlineButtonType"
        elif item.startswith("TL_buttonType"):
            parent = "ButtonType"
        elif item == "TL_keyboardInlineButtonRow":
            parent = "KeyboardInlineButtonRow"
        elif item == "TL_keyboardInlineButton":
            parent = "KeyboardInlineButton"
        elif item == "TL_keyboardButton":
            parent = "KeyboardButton"
        elif item.startswith("TL_documentAttribute"):
            parent = "DocumentAttribute"
        elif item.startswith("TL_inputPeer"):
            parent = "InputPeer"
        elif item.startswith("TL_inputStickerSet"):
            parent = "InputStickerSet"
        elif item.startswith("TL_update"):
            parent = "Updates" if item.startswith(("TL_updates", "TL_updateShort")) else "Update"
        cls = type(item, (getattr(self, parent) if parent else _TLObject,), {})
        setattr(self, item, cls)
        return cls


TLRPC = _TLRPCNamespace()
TLRPC.TL_photoSizeProgressive = type(
    "TL_photoSizeProgressive", (TLRPC.TL_photoSize,), {})


# The current SDK separates the action from the button. Older plugins identify
# actions by the legacy button class. Keep both views of the same snapshot.
_INLINE_BUTTONS = ("Url", "WebView", "UrlAuth", "Callback", "SwitchInline",
                   "Game", "Buy", "UserProfile", "Copy", "Disabled")
_REPLY_BUTTONS = ("Default", "RequestPhone", "RequestGeoLocation", "RequestPoll",
                  "RequestPeer", "SimpleWebView")
for _kind in _INLINE_BUTTONS + _REPLY_BUTTONS:
    if _kind != "Default":
        _name = "TL_keyboardButton" + _kind
        _base = TLRPC.TL_keyboardInlineButton if _kind in _INLINE_BUTTONS else TLRPC.TL_keyboardButton
        setattr(TLRPC, _name, type(_name, (_base,), {}))
TLRPC.TL_keyboardButtonRow = TLRPC.KeyboardButtonRow


def _keyboard_button(data, inline):
    kind = data.get("type")
    if kind not in (_INLINE_BUTTONS if inline else _REPLY_BUTTONS):
        kind = "Disabled" if inline else "Default"
    style = TLRPC.KeyboardButtonStyle(
        icon=int(data.get("icon") or 0), bg_primary=bool(data.get("bg_primary")),
        bg_danger=bool(data.get("bg_danger")), bg_success=bool(data.get("bg_success")))
    fields = {}
    if kind == "Callback":
        fields["requires_password"] = bool(data.get("requires_password"))
        if not fields["requires_password"]:
            fields["data"] = base64.b64decode(data.get("data", ""), validate=True)
    elif kind in ("Url", "WebView", "SimpleWebView"):
        fields["url"] = data.get("url", "")
    elif kind == "SwitchInline":
        fields.update(query=data.get("query", ""), same_peer=bool(data.get("same_peer")))
    elif kind == "UserProfile":
        fields["user_id"] = int(data.get("user_id") or 0)
    elif kind == "Copy":
        fields["copy_text"] = data.get("copy_text", "")
    prefix = "TL_inlineButtonType" if inline else "TL_buttonType"
    action = getattr(TLRPC, prefix + kind)(**fields)
    name = "TL_keyboardButton" + ("" if kind == "Default" else kind)
    return getattr(TLRPC, name)(text=data.get("text", ""), style=style, type=action, **fields)


def reply_markup(data):
    inline = data.get("inline", True)
    row = TLRPC.TL_keyboardInlineButtonRow if inline else TLRPC.KeyboardButtonRow
    markup = TLRPC.TL_replyInlineMarkup if inline else TLRPC.TL_replyKeyboardMarkup
    rows = _ArrayList(row(buttons=_ArrayList(_keyboard_button(b, inline) for b in buttons))
                      for buttons in data.get("rows", []))
    return markup(rows=rows, placeholder=data.get("placeholder", ""),
                  **{k: bool(data.get(k)) for k in ("resize", "single_use", "selective",
                                                     "is_persistent", "force_reply")})


class _JList(list):
    def size(self):
        return len(self)

    def get(self, index):
        return self[index]

    def isEmpty(self):
        return not self


class _File:
    def __init__(self, base, child=None):
        base = getattr(base, "_path", base)
        self._path = os.path.join(str(base), str(child)) if child else str(base)

    def getAbsolutePath(self):
        return os.path.abspath(self._path)

    def getPath(self):
        return self._path

    def getName(self):
        return os.path.basename(self._path)

    def exists(self):
        return os.path.exists(self._path)

    def isDirectory(self):
        return os.path.isdir(self._path)

    def length(self):
        return os.path.getsize(self._path) if os.path.exists(self._path) else 0

    def mkdirs(self):
        os.makedirs(self._path, exist_ok=True)
        return True

    mkdir = mkdirs

    def delete(self):
        try:
            os.remove(self._path)
            return True
        except OSError:
            return False

    def listFiles(self):
        if not os.path.isdir(self._path):
            return []
        return [_File(self._path, name) for name in os.listdir(self._path)]

    def __str__(self):
        return self._path

    def toString(self):
        return self._path


def _files_dir():
    return _File(os.path.join(os.environ.get("TEMP", "."), "HeartGram", "plugins"))


def _media_from_info(info):
    path = info.get("path") or ""
    kind = info.get("type") or ""
    w, h = int(info.get("w") or 0), int(info.get("h") or 0)
    if kind == "photo":
        size = TLRPC.TL_photoSize(w=w, h=h, type="y", _path=path)
        photo = TLRPC.TL_photo(id=int(info.get("id") or 0), sizes=_JList([size]), _path=path)
        return TLRPC.TL_messageMediaPhoto(photo=photo)
    attributes = _ArrayList()
    duration = max(0, int(info.get("duration_ms") or 0)) / 1000.0
    if kind.startswith("sticker"):
        sticker_set = None
        if info.get("set_id") and int(info["set_id"]):
            sticker_set = TLRPC.TL_inputStickerSetID(id=int(info["set_id"]),
                                                       access_hash=int(info["set_hash"]))
        elif info.get("set_name"):
            sticker_set = TLRPC.TL_inputStickerSetShortName(short_name=info["set_name"])
        attributes.append(TLRPC.TL_documentAttributeSticker(alt=info.get("alt", ""), stickerset=sticker_set))
        attributes.append(TLRPC.TL_documentAttributeImageSize(w=w, h=h))
    if kind in ("gif", "video", "sticker_video", "round_video"):
        attributes.append(TLRPC.TL_documentAttributeVideo(
            w=w, h=h, duration=duration, round_message=kind == "round_video"))
    if kind in ("voice", "audio"):
        attributes.append(TLRPC.TL_documentAttributeAudio(
            voice=kind == "voice", duration=int(duration), title=info.get("title", ""),
            performer=info.get("performer", "")))
    if info.get("file_name"):
        attributes.append(TLRPC.TL_documentAttributeFilename(file_name=info["file_name"]))
    if kind == "gif":
        attributes.append(TLRPC.TL_documentAttributeAnimated())
    document = TLRPC.TL_document(
        id=int(info.get("id") or 0), mime_type=info.get("mime") or "", attributes=attributes,
        file_name=info.get("file_name") or os.path.basename(path),
        size=int(info.get("size") or 0), _duration=duration,
        _path=path, _gif=(kind == "gif"), _kind=kind)
    return TLRPC.TL_messageMediaDocument(document=document)


# Retain a bounded set of peer snapshots, always scoped to the originating account.
_known_users = {}
_known_documents = {}
_self_ids = {}


def clear_account(account):
    for cache in (_known_users, _known_documents):
        for key in list(cache):
            if key[0] == account:
                cache.pop(key, None)
    _self_ids.pop(account, None)


def _status(document):
    return TLRPC.TL_emojiStatus(document_id=int(document)) if int(document or 0) else None


class _AnimatedEmojiDrawable:
    @staticmethod
    def findDocument(account, doc_id):
        return _known_documents.get((int(account), int(doc_id)))


class _DialogObject:
    @staticmethod
    def isEncryptedDialog(dialog):
        # This client exposes only ordinary cloud chats in plugin contexts.
        return False

    @staticmethod
    def getEmojiStatusDocumentId(status):
        return int(getattr(status, "document_id", None) or 0)

    @staticmethod
    def getPeerDialogId(peer):
        return to_dialog_id(peer)


class _ChatObject:
    @staticmethod
    def isForum(chat):
        return bool(chat and chat.forum)

    @staticmethod
    def isChannel(chat):
        return isinstance(chat, TLRPC.TL_channel)

    @staticmethod
    def canSendMessages(chat):
        return bool(chat and chat.can_send_messages)

    @staticmethod
    def isMegagroup(chat):
        return bool(chat and chat.megagroup)


class _Long(int):
    @classmethod
    def valueOf(cls, value):
        return cls(value)

    def longValue(self):
        return int(self)

    intValue = longValue


class _JavaClassLoader:
    @staticmethod
    def forName(name, *args):
        from desktop_hooks import JavaClass
        return JavaClass(str(name))


def current_dialog():
    origin = _invocation.get()
    return origin[2] if origin else None


_scoped_account = ContextVar("plugin_account", default=None)


def hook_account():
    scoped = _scoped_account.get()
    return scoped if scoped is not None else getattr(current_dialog(), "account", None)


def current_account(account=None):
    if account is not None:
        return int(account)
    bound = hook_account()
    if bound is not None:
        return bound
    selected = _UserConfig.selectedAccount
    return selected if selected >= 0 else None


def remember(account, peer_id, name, username="", **attributes):
    key = (account, peer_id)
    if not peer_id:
        return None
    previous = _known_users.get(key)
    if previous and not name and not username:
        return previous
    if peer_id > 0:
        first, _, last = str(name or "").partition(" ")
        obj = TLRPC.TL_user(id=peer_id, first_name=first, last_name=last,
                            username=username, deleted=False, bot=False, premium=False)
    else:
        cls = TLRPC.TL_chat if attributes.get("kind") == "chat" else TLRPC.TL_channel
        obj = cls(id=-peer_id, title=name, username=username)
    if previous and type(obj) is type(previous):
        for field in ("forum", "megagroup", "broadcast", "bot", "emoji_status", "can_send_messages"):
            setattr(obj, field, getattr(previous, field, None))
    vars(obj).update(attributes)
    if len(_known_users) >= 512 and key not in _known_users:
        _known_users.pop(next(iter(_known_users)), None)
    _known_users[key] = obj
    return obj


def peer_object(dialog, kind=None):
    dialog = int(dialog or 0)
    if dialog > 0:
        return TLRPC.TL_peerUser(user_id=dialog, chat_id=0, channel_id=0)
    if kind == "chat":
        return TLRPC.TL_peerChat(user_id=0, chat_id=-dialog, channel_id=0)
    return TLRPC.TL_peerChannel(user_id=0, chat_id=0, channel_id=-dialog)


def bind_peers(data):
    account = data.get("account", 0)
    peer = int(data.get("peer") or 0)
    me = int(data.get("self_id") or 0)
    if me:
        if _self_ids.get(account, me) != me:
            clear_account(account)
        _self_ids[account] = me
        remember(account, me, data.get("self_name", ""), data.get("self_username", ""))
    return remember(account, peer, data.get("peer_name", ""), data.get("peer_username", ""),
                    kind=data.get("peer_kind"), bot=data.get("bot", False),
                    can_send_messages=data.get("can_send", False), forum=data.get("forum", False),
                    emoji_status=_status(data.get("emoji_status")),
                    broadcast=data.get("broadcast", False), megagroup=data.get("megagroup", False))


class _UsersRegistry:
    def __init__(self, account=None):
        self.currentAccount = current_account(account)

    @classmethod
    def getInstance(cls, account=None):
        return cls(account)

    def getUser(self, user_id):
        from desktop_hooks import invoke
        return invoke(("MessagesController", "getUser"), self, [user_id],
                      lambda uid: _known_users.get((self.currentAccount, int(uid or 0))),
                      current_dialog())

    def getChat(self, chat_id):
        from desktop_hooks import invoke
        return invoke(("MessagesController", "getChat"), self, [chat_id],
                      lambda cid: _known_users.get((self.currentAccount, -abs(int(cid or 0)))),
                      current_dialog())

    def getUserOrChat(self, peer):
        if isinstance(peer, str) and not peer.lstrip("-").isdigit():
            name = peer.lstrip("@").casefold()
            return next((obj for (account, _), obj in reversed(list(_known_users.items()))
                         if account == self.currentAccount and name
                         and str(obj.username or "").casefold() == name), None)
        return self.getUser(peer) if int(peer) > 0 else self.getChat(peer)

    def getUserFull(self, user_id):
        return None


class _UserConfig:
    selectedAccount = -1

    def __init__(self, account=None):
        self.currentAccount = current_account(account)
        self.clientUserId = _self_ids.get(self.currentAccount, 0)

    @classmethod
    def getInstance(cls, account=None):
        return cls(account)

    def getClientUserId(self):
        return self.clientUserId

    def getCurrentUser(self):
        return _known_users.get((self.currentAccount, self.clientUserId))


class MessageObject:
    def __init__(self, peer=0, msg_id=0, media_info=None, text="", out=False,
                 date=0, sender_id=0):
        media = _media_from_info(media_info) if media_info else None
        self.messageOwner = TLRPC.TL_message(
            id=msg_id, dialog_id=peer, media=media, message=text,
            _path=(media_info or {}).get("path"), out=bool(out), date=int(date),
            from_id=(TLRPC.TL_peerChannel(channel_id=-int(sender_id)) if int(sender_id) < 0
                     else TLRPC.TL_peerUser(user_id=int(sender_id))),
            entities=_JList(), reply_to=None, fwd_from=None)
        self.messageText = text
        self.id = msg_id
        self._out = bool(out)
        self._sender_id = int(sender_id)
        self.currentAccount = getattr(peer, "account", current_account())

    @staticmethod
    def from_context(context, notify=True):
        sender = int(context.get("sender_id") or 0)
        account = context.get("account", 0)
        peer = DialogId(context.get("peer") or 0, account, context.get("topic", 0))
        bind_peers(context)
        if sender != peer:
            remember(account, sender, context.get("sender_name", ""), context.get("sender_username", ""),
                     emoji_status=_status(context.get("sender_emoji_status")))
        for entry in context.get("emoji_documents", ()):
            key = account, int(entry["id"])
            if len(_known_documents) >= 512 and key not in _known_documents:
                _known_documents.pop(next(iter(_known_documents)), None)
            sticker_set = TLRPC.TL_inputStickerSetID(id=int(entry["set_id"]),
                                                       access_hash=int(entry["set_hash"]))
            attr = TLRPC.TL_documentAttributeCustomEmoji(alt=entry.get("alt", ""), stickerset=sticker_set)
            _known_documents[key] = TLRPC.TL_document(id=key[1], attributes=_ArrayList([attr]))
        obj = MessageObject(peer, int(context.get("message_id") or 0),
                            context.get("reply_media") or None, str(context.get("message_text") or ""),
                            context.get("out"), context.get("date") or 0, sender)
        obj.currentAccount = account
        owner = obj.messageOwner
        owner.peer_id = peer_object(peer, context.get("peer_kind"))
        owner.entities = to_entities(context.get("entities"))
        owner.via_bot_id = int(context.get("via_bot_id") or 0)
        owner.edit_date = int(context.get("edit_date") or 0)
        owner.post = bool(context.get("post"))
        owner.silent = bool(context.get("silent"))
        owner.mentioned = bool(context.get("mentioned"))
        owner.pinned = bool(context.get("pinned"))
        if "forward" in context:
            header = context["forward"]
            owner.fwd_from = TLRPC.TL_messageFwdHeader(
                date=int(header.get("date") or 0),
                from_id=peer_object(header["peer"]) if header.get("peer") else None)
        obj.caption = obj.messageText if owner.media and obj.messageText else None
        if context.get("reply_to") or context.get("topic"):
            owner.reply_to = TLRPC.TL_messageReplyHeader(reply_to_msg_id=context.get("reply_to", 0),
                                                          reply_to_top_id=context.get("topic", 0))
        if notify:
            from desktop_hooks import invoke
            invoke(("MessageObject", "<init>"), obj, [account, owner, False, False],
                   lambda *args: None, peer)
        return obj

    def hasInlineBotButtons(self):
        markup = self.messageOwner.reply_markup
        return isinstance(markup, TLRPC.TL_replyInlineMarkup) and bool(markup.rows)

    def getFromPeerObject(self):
        return _known_users.get((self.currentAccount, self._sender_id))

    def getTopicId(self, *args):
        # Android also exposes MessageObject.getTopicId(account, owner, ...).
        owner = self.messageOwner if isinstance(self, MessageObject) else (args[0] if args else self)
        return (getattr(getattr(owner, "dialog_id", None), "topic", 0)
                or getattr(getattr(owner, "reply_to", None), "reply_to_top_id", 0) or 0)

    def isOutOwner(self):
        return self._out

    isOut = isOutOwner

    def getFromChatId(self):
        return self._sender_id

    def _read(self, name, value):
        from desktop_hooks import invoke
        return invoke(("MessageObject", name), self, [], lambda: value, self.messageOwner.dialog_id)

    def getSenderId(self):
        return self._read("getSenderId", self._sender_id)

    def isForwarded(self):
        return self.messageOwner.fwd_from is not None

    def isFromUser(self):
        return self._sender_id > 0

    def isFromChat(self):
        return self.getDialogId() < 0

    def isMediaEmpty(self):
        return self.messageOwner.media is None

    def isReply(self):
        return self.messageOwner.reply_to is not None

    def isVoice(self):
        return self.isVoiceDocument(self.getDocument())

    def isMusic(self):
        return self.isMusicDocument(self.getDocument())

    def isRoundVideo(self):
        return self.isRoundVideoDocument(self.getDocument())

    def getDuration(self):
        return int(getattr(self.getDocument(), "_duration", 0) or 0)

    def getSize(self):
        return int(getattr(self.getDocument(), "size", 0) or 0)

    @staticmethod
    def isRoundVideoDocument(document):
        return getattr(document, "_kind", "") == "round_video"

    @staticmethod
    def isMusicDocument(document):
        return getattr(document, "_kind", "") == "audio"

    @staticmethod
    def isVoiceDocument(document):
        return getattr(document, "_kind", "") == "voice"

    def isSticker(self):
        return self.isStickerDocument(self.getDocument())

    def isAnimatedSticker(self):
        return self.isAnimatedStickerDocument(self.getDocument())

    def isVideoSticker(self):
        return self.isVideoStickerDocument(self.getDocument())

    def isGif(self):
        return self.isGifDocument(self.getDocument())

    def isVideo(self):
        return getattr(self.getDocument(), "_kind", "") == "video"

    def isPhoto(self):
        return self.getPhoto() is not None

    def getFileName(self):
        return getattr(self.getDocument(), "file_name", "") or ""

    def getMimeType(self):
        return "image/jpeg" if self.isPhoto() else getattr(self.getDocument(), "mime_type", None)

    def __getattr__(self, item):
        if item.startswith("__") and item.endswith("__"):
            raise AttributeError(item)
        if item.startswith(("is", "has", "can", "need")):
            return lambda *a, **k: False
        if item.startswith("get"):
            return lambda *a, **k: None
        return Stub("MessageObject." + item)

    def getId(self):
        return self._read("getId", self.id)

    def getDialogId(self):
        return self._read("getDialogId", self.messageOwner.dialog_id)

    # Android exposes both obj.getDocument() and MessageObject.getDocument(owner).
    def getDocument(self):
        owner = self.messageOwner if isinstance(self, MessageObject) else self
        value = getattr(getattr(owner, "media", None), "document", None)
        return self._read("getDocument", value) if isinstance(self, MessageObject) else value

    def getPhoto(self):
        owner = self.messageOwner if isinstance(self, MessageObject) else self
        value = getattr(getattr(owner, "media", None), "photo", None)
        return self._read("getPhoto", value) if isinstance(self, MessageObject) else value

    @staticmethod
    def isGifDocument(document, *args):
        return bool(getattr(document, "_gif", False))

    @staticmethod
    def isStickerDocument(document):
        return str(getattr(document, "_kind", "") or "").startswith("sticker")

    @staticmethod
    def isAnimatedStickerDocument(document, *args):
        return getattr(document, "_kind", "") == "sticker_animated"

    @staticmethod
    def isVideoStickerDocument(document):
        return getattr(document, "_kind", "") == "sticker_video"

    @staticmethod
    def isVideoDocument(document):
        return getattr(document, "_kind", "") in ("video", "gif")


class _FileLoader:
    PRIORITY_LOW = 0
    PRIORITY_NORMAL = 1
    PRIORITY_HIGH = 3
    PRIORITY_STREAM = 4

    @staticmethod
    def getInstance(*args):
        return _FileLoader

    @staticmethod
    def getPathToMessage(owner, *args):
        path = getattr(owner, "_path", None)
        return _File(path) if path else None

    @staticmethod
    def getPathToAttach(obj, *args):
        path = getattr(obj, "_path", None)
        return _File(path) if path else None

    @staticmethod
    def loadFile(*args, **kwargs):
        return None


# Bitmaps backed by Pillow, enough for plugins that decode a file, convert
# it and write it back out.

class _CompressFormat:
    PNG = "PNG"
    JPEG = "JPEG"
    WEBP = "WEBP"
    WEBP_LOSSLESS = "WEBP"
    WEBP_LOSSY = "WEBP"


class _Config:
    ARGB_8888 = "RGBA"
    RGB_565 = "RGB"
    ALPHA_8 = "L"


class _Bitmap:
    CompressFormat = _CompressFormat
    Config = _Config

    def __init__(self, image):
        self._image = image

    @staticmethod
    def createBitmap(*args):
        from PIL import Image
        if args and isinstance(args[0], _Bitmap):
            return _Bitmap(args[0]._image.copy())
        width, height = int(args[0]), int(args[1])
        return _Bitmap(Image.new("RGBA", (width, height), (0, 0, 0, 0)))

    @staticmethod
    def createScaledBitmap(bitmap, width, height, *args):
        return _Bitmap(bitmap._image.resize((int(width), int(height))))

    def getWidth(self):
        return self._image.width

    def getHeight(self):
        return self._image.height

    def hasAlpha(self):
        return "A" in self._image.getbands()

    def isRecycled(self):
        return False

    def recycle(self):
        pass

    def compress(self, fmt, quality, stream):
        import io
        image = self._image
        if fmt == "JPEG" and image.mode not in ("RGB", "L"):
            image = image.convert("RGB")
        buffer = io.BytesIO()
        image.save(buffer, fmt or "PNG", quality=int(quality or 100))
        stream.write(buffer.getvalue())
        return True


class _BitmapFactory:
    @staticmethod
    def decodeFile(path, *args):
        try:
            from PIL import Image
            image = Image.open(str(getattr(path, "_path", path)))
            image.load()
            return _Bitmap(image.convert("RGBA"))
        except Exception:
            return None

    @staticmethod
    def decodeByteArray(data, offset=0, length=None, *args):
        try:
            import io
            from PIL import Image
            data = bytes(data)
            end = None if length is None else offset + length
            image = Image.open(io.BytesIO(data[offset:end]))
            image.load()
            return _Bitmap(image.convert("RGBA"))
        except Exception:
            return None


class _FileOutputStream:
    def __init__(self, path, append=False):
        path = str(getattr(path, "_path", path))
        self._file = open(path, "ab" if append else "wb")

    def write(self, data, offset=0, length=None):
        if isinstance(data, int):
            self._file.write(bytes([data & 0xFF]))
            return
        data = bytes(data)
        end = None if length is None else offset + length
        self._file.write(data[offset:end])

    def flush(self):
        self._file.flush()

    def close(self):
        self._file.close()


class _ByteArrayOutputStream:
    def __init__(self, *args):
        self._data = bytearray()

    def write(self, data, offset=0, length=None):
        if isinstance(data, int):
            self._data.append(data & 0xFF)
            return
        data = bytes(data)
        end = None if length is None else offset + length
        self._data.extend(data[offset:end])

    def toByteArray(self):
        return bytes(self._data)

    def size(self):
        return len(self._data)

    def flush(self):
        pass

    def close(self):
        pass


class _TimeUnit:
    MILLISECONDS, SECONDS, MINUTES = 0.001, 1, 60


class _CountDownLatch:
    def __init__(self, count):
        self._count = max(0, int(count))
        self._lock = threading.Condition()

    def getCount(self):
        return self._count

    def countDown(self):
        with self._lock:
            if self._count:
                self._count -= 1
                if not self._count:
                    self._lock.notify_all()

    def wait(self, timeout=None, unit=1):
        # The GUI thread also delivers the native response.
        if threading.current_thread() is threading.main_thread():
            return not self._count
        seconds = max(0, float(timeout) * unit) if timeout is not None else None
        with self._lock:
            return self._lock.wait_for(lambda: not self._count, seconds)


setattr(_CountDownLatch, "await", _CountDownLatch.wait)


class _ImageLocation:
    TYPE_SMALL, TYPE_BIG = 0, 1

    @staticmethod
    def getForUserOrChat(account, peer, size):
        if not isinstance(peer, (TLRPC.User, TLRPC.Chat)) or not peer.id:
            return None
        from desktop_events import request_async
        ident = int(peer.id) * (-1 if isinstance(peer, TLRPC.Chat) else 1)
        photo = TLRPC.TL_photoSize(_path=None)
        def ready(path, error):
            photo._path = path if not error else None
        if not request_async(None, ready, account, avatar_id=ident):
            return None
        return TLRPC.FileLocation(photoSize=photo, location=photo)

    @staticmethod
    def getForObject(size, parent=None):
        return size

    @staticmethod
    def getForPhoto(size, photo=None):
        return size

    @staticmethod
    def getForDocument(*args):
        return args[0] if args else None


class _ArrayList(list):
    """java.util.ArrayList: plugins build entity lists with it and check
    isinstance, so it has to be a real class."""

    def __init__(self, values=None):
        list.__init__(self, list(values) if values is not None and not isinstance(values, int) else [])

    def add(self, *args):
        if len(args) == 2:
            self.insert(int(args[0]), args[1])
        else:
            self.append(args[0])
        return True

    def addAll(self, values):
        self.extend(list(values))
        return True

    def get(self, index):
        return self[int(index)]

    def set(self, index, value):
        old = self[int(index)]
        self[int(index)] = value
        return old

    def size(self):
        return len(self)

    def isEmpty(self):
        return not self

    def contains(self, value):
        return value in self

    def clear(self):
        del self[:]

    def toArray(self, *args):
        return list(self)


class _HashMap(dict):
    def put(self, key, value):
        old = self.get(key)
        self[key] = value
        return old

    def containsKey(self, key):
        return key in self

    def size(self):
        return len(self)

    def isEmpty(self):
        return not self

    def keySet(self):
        return list(self.keys())

    def values(self):
        return list(dict.values(self))


class _HashSet(set):
    def add(self, value):
        had = value in self
        set.add(self, value)
        return not had

    def contains(self, value):
        return value in self

    def size(self):
        return len(self)

    def isEmpty(self):
        return not self


_ENTITY_KINDS = {
    "TL_messageEntityBold": "bold",
    "TL_messageEntityItalic": "italic",
    "TL_messageEntityUnderline": "underline",
    "TL_messageEntityStrike": "strike",
    "TL_messageEntityCode": "code",
    "TL_messageEntityPre": "pre",
    "TL_messageEntityTextUrl": "url",
    "TL_messageEntitySpoiler": "spoiler",
    "TL_messageEntityBlockquote": "blockquote",
    "TL_messageEntityCustomEmoji": "custom_emoji",
}


def to_entities(items):
    result = _ArrayList()
    types = {v: k for k, v in _ENTITY_KINDS.items()}
    for item in items or ():
        if not isinstance(item, (list, tuple)) or len(item) < 3:
            continue
        kind, offset, length = item[:3]
        data = item[3] if len(item) > 3 else ""
        if kind == "blockquote_collapsed":
            kind, data = "blockquote", "1"
        if kind not in types:
            continue
        value = getattr(TLRPC, types[kind])(offset=offset, length=length)
        if kind == "url":
            value.url = data
        elif kind == "pre":
            value.language = data
        elif kind == "blockquote":
            value.collapsed = bool(data)
        elif kind == "custom_emoji":
            value.document_id = int(data) if str(data).isdigit() else 0
        result.append(value)
    return result


def entities_to_list(entities):
    """TLRPC entity objects of a plugin as [kind, offset, length, data]."""
    result = []
    for entity in list(entities or []):
        if isinstance(entity, (list, tuple)):
            result.append(list(entity))
            continue
        materialize = getattr(entity, "to_tlrpc_object", None)
        if callable(materialize):
            entity = materialize()
        kind = _ENTITY_KINDS.get(type(entity).__name__)
        if not kind:
            continue
        data = ""
        if kind == "url":
            data = str(getattr(entity, "url", "") or "")
        elif kind == "pre":
            data = str(getattr(entity, "language", "") or "")
        elif kind == "custom_emoji":
            data = str(getattr(entity, "document_id", 0) or 0)
        elif kind == "blockquote" and getattr(entity, "collapsed", False):
            kind = "blockquote_collapsed"
        result.append([
            kind,
            int(getattr(entity, "offset", 0) or 0),
            int(getattr(entity, "length", 0) or 0),
            data,
        ])
    return result


def jclass(name):
    name = str(name)
    if name == "org.telegram.messenger.SendMessagesHelper$SendMessageParams":
        return SendMessageParams
    if name.startswith(("org.telegram.tgnet.TLRPC$", "org.telegram.tgnet.tl.TL_keyboard$")):
        return getattr(TLRPC, name.split("$", 1)[1])
    module, _, attr = name.rpartition(".")
    existing = SHIMS.get(module, {}).get(attr)
    if existing is not None:
        return existing
    from hook_utils import find_class
    return find_class(name) or Stub(name)


SHIMS = {
    "android.widget": {"Toast": _Toast},
    "android.net": {"Uri": _Uri},
    "android.content": {
        "Intent": _Intent,
        "Context": _Context,
        "ClipData": _ClipData,
        "ClipboardManager": _ClipboardManager,
    },
    "org.telegram.messenger.browser": {"Browser": _Browser},
    "org.telegram.messenger": {
        "ApplicationLoader": _ApplicationLoader,
        "BuildVars": _BuildVars,
        "MessageObject": MessageObject,
        "ChatObject": _ChatObject,
        "DialogObject": _DialogObject,
        "MessagesController": _UsersRegistry,
        "UserConfig": _UserConfig,
        "FileLoader": _FileLoader,
        "ImageLocation": _ImageLocation,
        "ImageLoader": _media.ImageLoader,
        "AndroidUtilities": _AndroidUtilities("AndroidUtilities"),
        "LocaleController": _LocaleController("LocaleController"),
    },
    "org.telegram.ui": {"LaunchActivity": _LaunchActivity},
    "org.telegram.tgnet": {"TLRPC": TLRPC},
    "org.telegram.tgnet.tl": {"TL_keyboard": TLRPC},
    "android.media": {
        "MediaMetadataRetriever": _media.MediaMetadataRetriever,
    },
    "org.telegram.ui.Components": {
        "AnimatedEmojiDrawable": _AnimatedEmojiDrawable,
        "RLottieDrawable": _media.RLottieDrawable,
        "AnimatedFileDrawable": _media.AnimatedFileDrawable,
    },
    "java.lang": {"Long": _Long, "Integer": _Long, "Class": _JavaClassLoader, "String": str},
    "java.util.concurrent": {"CountDownLatch": _CountDownLatch, "TimeUnit": _TimeUnit},
    "java.util": {
        "Locale": _JavaLocale,
        "ArrayList": _ArrayList,
        "List": _ArrayList,
        "HashMap": _HashMap,
        "Map": _HashMap,
        "HashSet": _HashSet,
    },
    "com.exteragram.messenger.plugins": {
        "PluginsController": _PluginsController,
    },
    "java.io": {
        "File": _File,
        "FileOutputStream": _FileOutputStream,
        "ByteArrayOutputStream": _ByteArrayOutputStream,
    },
    "android.graphics": {"Bitmap": _Bitmap, "BitmapFactory": _BitmapFactory},
    "java": {
        "jclass": jclass,
        "dynamic_proxy": _dynamic_proxy,
        "jarray": lambda kind: (lambda values: list(values)),
        "cast": lambda kind, value: value,
        "jint": int,
        "jlong": int,
        "jboolean": bool,
        "jfloat": float,
        "jdouble": float,
    },
}

ROOTS = ("java", "android", "androidx", "org", "com", "kotlin", "dalvik",
         "de", "me", "io")


class _StubModule(type(sys)):
    def __getattr__(self, item):
        if item.startswith("__") and item.endswith("__"):
            raise AttributeError(item)
        value = Stub(self.__name__ + "." + item)
        setattr(self, item, value)
        return value


class _Finder(importlib.abc.MetaPathFinder, importlib.abc.Loader):
    def find_spec(self, fullname, path, target=None):
        root = fullname.split(".")[0]
        if root not in ROOTS:
            return None
        if root in ("io", "me", "de") and not fullname.startswith(
                ("de.robv", "me.", "io.")):
            return None
        return importlib.machinery.ModuleSpec(fullname, self, is_package=True)

    def create_module(self, spec):
        module = _StubModule(spec.name)
        module.__path__ = []
        for key, value in SHIMS.get(spec.name, {}).items():
            setattr(module, key, value)
        return module

    def exec_module(self, module):
        pass


# Android paths: plugins keep fonts and files under /storage/emulated/0 and
# read system fonts from /system/fonts. Without a redirect they would land in
# the root of whatever drive the client runs from.

STORAGE_ROOT = ""
_ANDROID_PREFIXES = ("/storage/emulated/0", "/sdcard", "/system/fonts")


def _redirect(path):
    if not isinstance(path, str) or not STORAGE_ROOT:
        return path
    normal = path.replace("\\", "/")
    if normal.startswith("/system/fonts"):
        rest = normal[len("/system/fonts"):].lstrip("/")
        windows = os.path.join(os.environ.get("WINDIR", "C:/Windows"), "Fonts")
        return os.path.join(windows, rest) if rest else windows
    for prefix in _ANDROID_PREFIXES[:2]:
        if normal == prefix or normal.startswith(prefix + "/"):
            rest = normal[len(prefix):].lstrip("/")
            return os.path.join(STORAGE_ROOT, rest) if rest else STORAGE_ROOT
    if normal.startswith("/storage/emulated/0") or normal.startswith("/storage/"):
        return os.path.join(STORAGE_ROOT, normal[len("/storage/"):])
    return path


def _patch_paths():
    import builtins
    import io
    import os as _os
    if getattr(_os, "_heartgram_patched", False):
        return
    _os._heartgram_patched = True

    def wrap(fn, count=1):
        def inner(*args, **kwargs):
            args = tuple(_redirect(a) if i < count else a
                         for i, a in enumerate(args))
            return fn(*args, **kwargs)
        inner.__name__ = getattr(fn, "__name__", "wrapped")
        return inner

    builtins.open = wrap(builtins.open)
    io.open = builtins.open
    for name in ("makedirs", "mkdir", "listdir", "remove", "unlink",
                 "scandir", "stat", "rmdir", "walk"):
        if hasattr(_os, name):
            setattr(_os, name, wrap(getattr(_os, name)))
    for name in ("exists", "isfile", "isdir", "getsize", "getmtime"):
        setattr(_os.path, name, wrap(getattr(_os.path, name)))
    _os.rename = wrap(_os.rename, 2)
    _os.replace = wrap(_os.replace, 2)


class _ExistingModule(importlib.abc.Loader):
    def __init__(self, module):
        self._module = module

    def create_module(self, spec):
        return self._module

    def exec_module(self, module):
        pass


class _PluginFinder(importlib.abc.MetaPathFinder):
    """`import zwylib` finds the plugin zwylib, as on the phone."""

    def find_spec(self, fullname, path, target=None):
        if "." in fullname:
            return None
        try:
            import extera_host
            plugins = extera_host.PLUGINS_DIR
        except Exception:
            return None
        module = extera_host.module_for(fullname)
        if module is not None:
            return importlib.machinery.ModuleSpec(
                fullname, _ExistingModule(module))
        candidate = os.path.join(plugins, fullname + ".plugin")
        if (not plugins or not os.path.isfile(candidate)
                or not extera_host.allow_source_import(fullname, candidate)):
            return None
        loader = importlib.machinery.SourceFileLoader(fullname, candidate)
        return importlib.util.spec_from_file_location(
            fullname, candidate, loader=loader)


def install(storage=""):
    global STORAGE_ROOT
    import client_utils as client
    from desktop_hooks import JavaClass
    SHIMS["org.telegram.messenger"].update(NotificationCenter=client.NotificationCenter,
                                            SendMessagesHelper=client._SendMessagesHelper)
    SHIMS["org.telegram.tgnet"]["ConnectionsManager"] = client.ConnectionsManager
    from desktop_events import ChatActivity, ProfileActivity
    for target in (ChatActivity, ProfileActivity):
        target.class_ = JavaClass("org.telegram.ui." + target.__name__)
        SHIMS["org.telegram.ui"][target.__name__] = target
    for target in (_UsersRegistry, client.NotificationCenter, MessageObject, _UserConfig,
                   client.ConnectionsManager, client._SendMessagesHelper, SendMessageParams):
        name = {client._SendMessagesHelper: "SendMessagesHelper", _UsersRegistry: "MessagesController",
                _UserConfig: "UserConfig", SendMessageParams: "SendMessagesHelper$SendMessageParams"}
        module = "tgnet" if target is client.ConnectionsManager else "messenger"
        target.class_ = JavaClass("org.telegram." + module + "." + name.get(target, target.__name__))
    if storage:
        STORAGE_ROOT = storage
        os.makedirs(storage, exist_ok=True)
        _patch_paths()
    if not any(isinstance(f, _PluginFinder) for f in sys.meta_path):
        sys.meta_path.insert(0, _PluginFinder())
    if not any(isinstance(f, _Finder) for f in sys.meta_path):
        sys.meta_path.append(_Finder())


# Send params

class DialogId(int):
    """Keep the original account and topic when a worker replies to params.peer."""

    def __new__(cls, peer, account=None, topic=0):
        value = super().__new__(cls, peer)
        value.account = account
        value.topic = topic
        return value


# A plugin may cast params.peer to a plain int before posting a queue task.
# Bind each invocation separately, including simultaneous calls for one chat.
_invocation = ContextVar("plugin_invocation", default=None)


def call_plugin(record, dialog, fn, *args):
    token = _invocation.set((record, record.instance, dialog))
    scope = _scoped_account.set(getattr(dialog, "account", None))
    try:
        return fn(*args)
    finally:
        _scoped_account.reset(scope)
        _invocation.reset(token)


def bind_callback(fn):
    context = copy_context()
    account = current_account()
    owner = _self_ids.get(account)
    if account is not None:
        context.run(_scoped_account.set, account)

    def run(*args, **kwargs):
        # A listener can be invoked repeatedly or recursively, including after
        # switching accounts. A reused slot must never receive an old callback.
        if owner and _self_ids.get(account) != owner:
            return
        current = context.copy()
        # Copy account and lifetime from registration, but use the hook stack
        # of the caller. A queued task starts a fresh call after the hook exits.
        from desktop_hooks import _running
        current.run(_running.set, _running.get())
        origin = current.get(_invocation)
        if origin:
            from desktop_hooks import _active
            if not current.run(_active, origin[0].id, origin[1]):
                return
        return current.run(fn if callable(fn) else fn.run, *args, **kwargs)
    return run


def callback_key(fn):
    # Every lookup of obj.method creates a fresh bound method. The stored
    # callback holds its receiver alive, so identity is stable until removal.
    # Do not call arbitrary plugin __eq__ or __hash__ while holding queue locks.
    origin = _invocation.get()
    owner = id(origin[1]) if origin else None
    if inspect.ismethod(fn):
        return owner, id(fn.__self__), id(fn.__func__)
    if inspect.isbuiltin(fn):
        return owner, id(fn.__self__), fn.__name__
    return owner, id(fn)


def call_listener(fn, *args):
    # A TypeError inside a callback must not execute that callback twice.
    try:
        inspect.signature(fn).bind(*args)
    except TypeError:
        return fn()
    except ValueError:
        pass
    return fn(*args)


class SendMessageParams:
    def __init__(self, peer=None, message="", reply_to=0, reply_media=None,
                 reply_context=None, account=None, topic=0):
        self.peer = DialogId(peer, account, topic) if peer is not None else None
        self.account = account
        self.message = message
        self.reply_media = dict(reply_media) if reply_media else None
        self.caption = None
        self.entities = _ArrayList()
        if reply_to and reply_context:
            self.replyToMsg = MessageObject.from_context(dict(reply_context, account=account))
            self.replyToMsg.messageOwner.dialog_id = self.peer
        else:
            self.replyToMsg = MessageObject(self.peer, reply_to, reply_media) if reply_to else None
        self.replyToTopMsg = MessageObject(self.peer, topic) if topic else None
        self.replyMarkup = None
        self.params = None
        self.notify = True
        self.scheduleDate = 0
        self.searchLinks = True
        self.photo = None
        self.document = None
        self.path = None


# Formatting

def _utf16_len(text):
    return len(text.encode("utf-16-le")) // 2


def _formatted(text, mode):
    from extera_utils.text_formatting import parse_raw, _materialize_entities
    plain, spans = parse_raw(text, mode)
    return plain, entities_to_list(_materialize_entities(spans))


def parse_html(text):
    return _formatted(text, "html")


def parse_markdown(text):
    return _formatted(text, "markdown")


def format_text(text, parse_mode):
    mode = (parse_mode or "").lower()
    if mode == "html":
        return parse_html(text)
    if mode == "markdown":
        return parse_markdown(text)
    return text, []


def to_dialog_id(peer):
    if isinstance(peer, Stub):
        return 0
    try:
        return int(peer)
    except Exception:
        user = getattr(peer, "user_id", None)
        if user:
            return int(user)
        group = getattr(peer, "channel_id", None) or getattr(peer, "chat_id", None)
        return -abs(int(group or 0))


def _gif_to_mp4(path):
    """A GIF re-encoded as a silent H.264 mp4: Telegram shows it as the same
    GIF, but the file is many times smaller and uploads at once."""
    try:
        import av
        from PIL import Image, ImageSequence
    except Exception:
        return None
    import tempfile
    target = None
    output = None
    try:
        with Image.open(path) as image:
            if not getattr(image, "is_animated", False) or not _extera.upload_dir:
                return None
            width, height = image.size
            scale = min(1.0, 720.0 / max(width, height))
            width = max(2, int(width * scale) // 2 * 2)
            height = max(2, int(height * scale) // 2 * 2)
            # Sample only timing on the first pass. Do not retain hundreds
            # of full RGB frames while waiting for the encoder.
            durations = [
                max(20, int(frame.info.get("duration", 80) or 80))
                for frame in ImageSequence.Iterator(image)
            ]
            median = sorted(durations)[len(durations) // 2]
            fps = max(5, min(50, round(1000.0 / median)))
            fd, target = tempfile.mkstemp(
                prefix="hg_gif_", suffix=".mp4", dir=_extera.upload_dir)
            os.close(fd)
            output = av.open(target, "w", options={"movflags": "+faststart"})
            stream = output.add_stream("libx264", rate=fps)
            stream.width = width
            stream.height = height
            stream.pix_fmt = "yuv420p"
            stream.options = {"crf": "26", "preset": "veryfast"}
            clock = 0
            index = 0
            image.seek(0)
            for frame, duration in zip(ImageSequence.Iterator(image), durations):
                clock += duration
                rgba = frame.convert("RGBA")
                flat = Image.new("RGB", rgba.size, (255, 255, 255))
                flat.paste(rgba, mask=rgba.getchannel("A"))
                if flat.size != (width, height):
                    flat = flat.resize((width, height), Image.LANCZOS)
                while index * 1000 < clock * fps:
                    video = av.VideoFrame.from_image(flat)
                    video.pts = index
                    for packet in stream.encode(video):
                        output.mux(packet)
                    index += 1
        for packet in stream.encode(None):
            output.mux(packet)
        output.close()
        output = None
        if os.path.getsize(target) <= 0:
            raise OSError("empty GIF conversion")
        return target
    except Exception as e:
        _extera.log("gif to mp4 failed: " + repr(e))
        try:
            if output is not None:
                output.close()
            if target:
                os.remove(target)
        except Exception:
            pass
        return None


def _outgoing_text(text, parse_mode, entities):
    text = str(text or "")
    if entities and not parse_mode:
        return text, json.dumps(entities_to_list(entities))
    plain, tags = format_text(text, parse_mode)
    return plain, json.dumps(tags)


def _destination(peer, account, topic):
    if account is None:
        account = hook_account()
    origin = _invocation.get()
    if origin:
        record, instance, dialog = origin
        from desktop_hooks import _active
        if not _active(record.id, instance):
            raise RuntimeError("plugin unloaded before send")
        if account is None and isinstance(dialog, DialogId):
            account = dialog.account
        if (not isinstance(peer, DialogId) and isinstance(dialog, DialogId)
                and to_dialog_id(peer) == dialog
                and (account is None or account == dialog.account)):
            peer = dialog
    if isinstance(peer, DialogId):
        owner = getattr(peer, "origin", None)
        if owner:
            import extera_host as host
            record = host._records.get(owner[0])
            if (not record or not record.enabled or not record.instance or host._safe_mode
                    or owner[1] != record.instance_token):
                raise RuntimeError("plugin unloaded before reply")
        sender = getattr(peer, "self_id", None)
        if sender and _self_ids.get(peer.account) != sender:
            raise RuntimeError("original account unavailable")
        if account is not None and peer.account is not None and account != peer.account:
            raise ValueError("account does not match the message's peer")
        account = peer.account if account is None else account
        topic = topic or peer.topic
    account = current_account(account)
    return int(account) if account is not None else -1, int(topic or 0)


def _send_options(silent, flag, schedule, owner):
    # Slot numbers can be reused before the main thread handles the send.
    if not (silent or flag or schedule or owner):
        return ()
    when = int(schedule or 0)
    if schedule and (isinstance(schedule, bool) or not 0 < when <= 0x7fffffff):
        raise ValueError("invalid scheduleDate")
    return (bool(silent), bool(flag), when) + ((int(owner),) if owner else ())


def send_file(peer, path, reply_to=0, as_document=False, caption=None,
              parse_mode=None, entities=None, account=None, topic=0, *,
              silent=False, spoiler=False, schedule=0):
    path = str(getattr(path, "_path", path) or "")
    if not path or not os.path.exists(path):
        _extera.log("send_file: no such file " + repr(path))
        return
    destination = _destination(peer, account, topic)
    owner = _self_ids.get(destination[0])
    options = _send_options(silent, spoiler, schedule, owner)
    text, tags = _outgoing_text(caption, parse_mode, entities)
    converted = _gif_to_mp4(path) if path.lower().endswith(".gif") else None
    try:
        # Encoding can outlive a plugin reload or a change of account.
        if (destination != _destination(peer, account, topic)
                or owner != _self_ids.get(destination[0])):
            raise RuntimeError("original upload destination unavailable")
        _extera.send_file(
            to_dialog_id(peer), converted or path, int(reply_to or 0),
            bool(as_document and not converted), text, tags, *destination, *options)
    except BaseException:
        # On success the native uploader owns the generated clip.
        if (converted and os.path.normcase(os.path.abspath(converted)) != os.path.normcase(os.path.abspath(path))
                and os.path.normcase(os.path.abspath(os.path.dirname(converted)))
                == os.path.normcase(os.path.abspath(_extera.upload_dir))
                and os.path.basename(converted).startswith("hg_gif_")):
            try:
                os.remove(converted)
            except OSError:
                pass
        raise


def send(peer, text, parse_mode=None, reply_to=0, entities=None, account=None, topic=0, *,
         silent=False, hide_preview=False, schedule=0):
    plain, tags = _outgoing_text(text, parse_mode, entities)
    destination = _destination(peer, account, topic)
    owner = _self_ids.get(destination[0])
    _extera.send_message(
        to_dialog_id(peer), plain, tags, int(reply_to or 0), *destination,
        *_send_options(silent, hide_preview, schedule, owner))
