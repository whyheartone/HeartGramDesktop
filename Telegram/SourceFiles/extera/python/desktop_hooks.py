"""Android SDK callbacks for the actual desktop adapter entry points.

These are typed Python objects at the Qt/Python boundary. No Android runtime,
method patching or injection into third-party classes is involved.
"""
import ast
import copy
import re
import traceback
from dataclasses import dataclass
from itertools import count
from contextvars import ContextVar

import _compat
import _extera
import extera_host as host


SEND = 1
INCOMING = 2
MENUS = 4
POST = 8
TYPING = 16
SCREENS = 32
APP = 64
READ_REQUESTS = ("TL_contacts_resolveUsername", "TL_messages_getStickerSet")
UPDATE_NAMES = ("TL_updates", "TL_updateNewMessage", "TL_updateNewChannelMessage",
                "TL_updateEditMessage", "TL_updateEditChannelMessage",
                "TL_updateDeleteMessages", "TL_updateDeleteChannelMessages")
SEND_NAME = "send_message_hook"
SEND_REQUEST = "TL_messages_sendMessage"
TYPING_REQUEST = "TL_messages_setTyping"
SITES = {
    "SendMessagesHelper": ("sendMessage",),
    "SendMessagesHelper$SendMessageParams": ("<init>",),
    "ConnectionsManager": ("sendRequest",),
    "MessagesController": ("processUpdates", "processUpdateArray", "processNewMessages",
                           "updateInterfaceWithMessages", "getUser", "getChat"),
    "NotificationCenter": ("postNotificationName",),
    "MessageObject": ("<init>", "getId", "getDialogId", "getSenderId", "getDocument", "getPhoto"),
    "ChatActivity": ("onFragmentCreate", "onResume", "onFragmentDestroy"),
    "ProfileActivity": ("onFragmentCreate",),
}

_sequence = count(1)
_methods = {}
_observers = {}
_pending = {}
_generation = 0
_update_epoch = ContextVar("plugin_update_epoch", default=None)


def advance_generation():
    global _generation
    _generation += 1


def generation():
    return _generation


def current_generation():
    return _update_epoch.get() in (None, _generation)


def _condition_node(node, values):
    if isinstance(node, ast.Constant) and isinstance(node.value, (bool, int, float, str, type(None))):
        return node.value
    if (isinstance(node, ast.UnaryOp) and isinstance(node.op, (ast.USub, ast.UAdd))
            and isinstance(node.operand, ast.Constant) and type(node.operand.value) in (int, float)):
        value = node.operand.value
        return -value if isinstance(node.op, ast.USub) else value
    if isinstance(node, ast.Name):
        return values[node.id]
    if isinstance(node, ast.BoolOp):
        parts = (_condition_node(value, values) for value in node.values)
        return all(parts) if isinstance(node.op, ast.And) else any(parts)
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.Not):
        return not _condition_node(node.operand, values)
    if isinstance(node, ast.Attribute) and not node.attr.startswith("_"):
        obj = _condition_node(node.value, values)
        return (obj if isinstance(obj, dict) else vars(obj))[node.attr]
    if isinstance(node, ast.Subscript) and isinstance(node.slice, ast.Constant):
        seq = _condition_node(node.value, values)
        if isinstance(seq, (list, tuple, dict)):
            return seq[node.slice.value]
    if isinstance(node, ast.Compare) and len(node.ops) == 1:
        a = _condition_node(node.left, values)
        b = _condition_node(node.comparators[0], values)
        op = node.ops[0]
        if isinstance(op, ast.Eq):
            return a == b
        if isinstance(op, ast.NotEq):
            return a != b
        if isinstance(op, ast.Gt):
            return a > b
        if isinstance(op, ast.Lt):
            return a < b
        if isinstance(op, ast.GtE):
            return a >= b
        if isinstance(op, ast.LtE):
            return a <= b
    raise ValueError("unsupported condition")


# Match quoted literals as a unit so command prefixes and punctuation stay intact.
_CONDITION_TOKENS = re.compile(r"""'(?:\\.|[^'\\])*'|"(?:\\.|[^"\\])*"|&&|\|\||!(?!=)""")
_OPERATORS = {"&&": " and ", "||": " or ", "!": " not "}


def matches(expression, values):
    """Only boolean logic and comparisons. Never execute expressions from menu metadata."""
    if expression is None or expression == "":
        return True
    if isinstance(expression, bool):
        return expression
    if not isinstance(expression, str) or len(expression) > 1024:
        return False
    try:
        source = _CONDITION_TOKENS.sub(lambda m: _OPERATORS.get(m[0], m[0]), expression)
        return bool(_condition_node(ast.parse(source.strip(), mode="eval").body,
                                    dict(values, null=None, true=True, false=False)))
    except (SyntaxError, ValueError, TypeError, KeyError, IndexError, RecursionError):
        return False


def class_name(clazz):
    if isinstance(clazz, str):
        name = clazz
    elif isinstance(clazz, JavaClass):
        return clazz.short
    elif isinstance(clazz, type):
        name = clazz.class_.short if isinstance(getattr(clazz, "class_", None), JavaClass) else clazz.__name__
    elif isinstance(clazz, _compat.Stub):
        name = clazz._name
    else:
        return ""
    return name.replace("/", ".").replace("SendMessagesHelper.SendMessageParams",
                                           "SendMessagesHelper$SendMessageParams").rsplit(".", 1)[-1]


@dataclass(frozen=True)
class JavaClass:
    name: str

    @property
    def short(self):
        return class_name(self.name)

    @property
    def class_(self):
        return self

    def getName(self):
        return self.name

    def getSimpleName(self):
        return self.short.split("$")[-1]

    def getDeclaredMethods(self):
        return [_Method(self, name) for name in SITES.get(self.short, ()) if name != "<init>"]

    getMethods = getDeclaredMethods

    def getDeclaredMethod(self, name, *types):
        return _Method(self, str(name), tuple(types))

    getMethod = getDeclaredMethod

    def getDeclaredConstructor(self, *types):
        return self.getDeclaredMethod("<init>", *types)

    getConstructor = getDeclaredConstructor

    def getDeclaredConstructors(self):
        return [self.getDeclaredConstructor()] if "<init>" in SITES.get(self.short, ()) else []

    def isInstance(self, value):
        return any(self.short == class_name(t) or self.getSimpleName() == t.__name__
                   for t in type(value).__mro__)

    def getInstance(self, account=None):
        import client_utils as client
        factories = {"MessagesController": client.get_messages_controller,
                     "NotificationCenter": client.get_notification_center,
                     "ConnectionsManager": client.get_connections_manager,
                     "UserConfig": client.get_user_config,
                     "SendMessagesHelper": client.get_send_messages_helper}
        return factories[self.short](account) if self.short in factories else None


@dataclass(frozen=True)
class _Method:
    owner: JavaClass
    name: str
    types: tuple = ()

    def getName(self):
        return self.name

    def getDeclaringClass(self):
        return self.owner

    def getParameterTypes(self):
        return list(self.types)

    def setAccessible(self, accessible):
        pass


class HookParam:
    def __init__(self, method, this, args):
        self.method = method
        self.thisObject = this
        self.args = _compat._ArrayList(args)
        self._result = self._throwable = None
        self.returnEarly = False
        self._extras = {}

    @property
    def java(self):
        return self

    def getResult(self):
        return self._result

    def getResultOrThrowable(self):
        if self.hasThrowable():
            if isinstance(self._throwable, BaseException):
                raise self._throwable
            raise RuntimeError(str(self._throwable))
        return self._result

    def getObjectExtra(self, key):
        return self._extras.get(key)

    def setObjectExtra(self, key, value):
        self._extras[key] = value

    def setResult(self, value):
        self._result, self._throwable, self.returnEarly = value, None, True

    def getThrowable(self):
        return self._throwable

    def setThrowable(self, value):
        self._result, self._throwable, self.returnEarly = None, value, True

    def hasThrowable(self):
        return self._throwable is not None

    result = property(getResult, setResult)
    throwable = property(getThrowable, setThrowable)


class BaseHook:
    def __init__(self, xposed_hook=None, before=None, after=None,
                 before_filters=None, after_filters=None):
        if before is not None:
            self.before_hooked_method = before
        if after is not None:
            self.after_hooked_method = after
        self.before_filters = before_filters
        self.after_filters = after_filters


class MethodHook(BaseHook):
    def before_hooked_method(self, param):
        pass

    def after_hooked_method(self, param):
        pass


class MethodReplacement(BaseHook):
    def replace_hooked_method(self, param):
        return None


class UnhookId(str):
    def __new__(cls, token, owner):
        value = super().__new__(cls, token)
        value.owner = owner
        return value

    def unhook(self):
        return remove(self.owner, self)


class UnhookIdList(list):
    def unhook(self):
        for item in self:
            item.unhook()


def _list(values):
    if values is None:
        return []
    return list(values) if isinstance(values, (tuple, list)) else [values]


class HookFilter:
    def __init__(self, kind, **data):
        self.kind, self.data = kind, data

    def to_dict(self):
        return {"type": self.kind, **self.data}

    @staticmethod
    def condition(expression, object=None):
        return HookFilter("condition", expression=expression, object=object)

    @staticmethod
    def or_(*filters):
        return HookFilter("or", filters=filters)


def _make_filter(kind):
    def make(*args, **kwargs):
        data = {}
        positional = list(args)
        if kind.startswith("argument_"):
            data["index"] = int(positional.pop(0) if positional else kwargs.pop("index"))
        if kind.endswith("instance_of"):
            data["class"] = positional.pop(0) if positional else kwargs.pop("cls")
        elif kind.endswith("_equal"):
            data["value"] = positional.pop(0) if positional else kwargs.pop("value")
        if positional or kwargs:
            raise TypeError(f"unexpected arguments to {kind}")
        return HookFilter(kind, **data)
    return make


for _target in ("argument", "result"):
    for _test in ("is_null", "not_null", "is_true", "is_false", "equal", "not_equal", "is_instance_of"):
        _kind = _target + "_" + _test
        _factory = staticmethod(_make_filter(_kind))
        setattr(HookFilter, _kind, _factory)
        setattr(HookFilter, "".join(word.title() for word in _kind.split("_")), _factory)
        if _target == "result" and _test in ("is_null", "not_null", "is_true", "is_false"):
            setattr(HookFilter, _kind.upper(), HookFilter(_kind))


HookFilter.Condition = staticmethod(HookFilter.condition)
HookFilter.Or = staticmethod(HookFilter.or_)


def hook_filters(*filters, before=None, after=None):
    def decorate(handler):
        handler.__hook_filters__ = {
            "positional": _list(filters[0]) if len(filters) == 1 else list(filters),
            "before": _list(before), "after": _list(after),
        }
        return handler
    return decorate


def _accept(rule, param, after=False):
    obj = rule if isinstance(rule, dict) else rule.to_dict()
    kind = obj.get("type", obj.get("kind", ""))
    if kind == "condition":
        return matches(obj.get("expression"), {"args": param.args, "result": param.result,
                       "thisObject": param.thisObject, "object": obj.get("object")})
    if kind == "or":
        return any(_accept(r, param, after) for r in obj["filters"])
    if kind.startswith("argument_"):
        index = obj.get("index", obj.get("arg_index", -1))
        if not 0 <= index < len(param.args):
            return False
        value = param.args[index]
    elif after and kind.startswith("result_"):
        value = param.result
    else:
        return False
    test = kind.split("_", 1)[1]
    if test == "is_null":
        return value is None
    if test == "not_null":
        return value is not None
    if test == "is_true":
        return value is True
    if test == "is_false":
        return value is False
    if test == "equal":
        return value == obj.get("value")
    if test == "not_equal":
        return value != obj.get("value")
    if test == "is_instance_of":
        cls = obj["class"]
        return isinstance(value, cls) if isinstance(cls, type) else JavaClass(class_name(cls)).isInstance(value)
    return False



def _active(plugin_id, instance):
    record = host._records.get(plugin_id)
    if (current_generation() and not host._safe_mode and record and record.enabled
            and record.instance is instance and instance is not None):
        return record
    return None


def _owner(plugin):
    return _active(plugin.id, plugin)


def _problem(plugin_id, site):
    host.log(f"[{plugin_id}] {site} failed:\n{traceback.format_exc(limit=4)}")


def _unsupported(plugin_id, site):
    record = host._records.get(plugin_id)
    if record and site not in record.unsupported and len(record.unsupported) < 16:
        record.unsupported.append(site)
        host.log(f"[{plugin_id}] unsupported desktop hook: {site}")


def register(plugin, method, handler=None, priority=50, filters=None, before=None, after=None,
             before_filters=None, after_filters=None):
    if not _owner(plugin):
        return None
    if isinstance(method, (tuple, list)) and len(method) == 2:
        method = JavaClass(class_name(method[0])).getDeclaredMethod(method[1])
    if not isinstance(method, _Method):
        _unsupported(plugin.id, "hook_method")
        return None
    key = method.owner.short, method.name
    if key[1] not in SITES.get(key[0], ()):
        _unsupported(plugin.id, ".".join(key))
        return None
    replace = getattr(handler, "replace_hooked_method", None)
    if handler is not None:
        before = before or getattr(handler, "before_hooked_method", None)
        after = after or getattr(handler, "after_hooked_method", None)
        if not (before or replace) and callable(handler):
            before = handler
    if not any(callable(fn) for fn in (before, after, replace)):
        raise TypeError("hook_method requires a handler or before=/after=")
    pre = _list(before_filters) + _list(getattr(handler, "before_filters", None))
    post = _list(after_filters) + _list(getattr(handler, "after_filters", None))
    if isinstance(filters, dict) and ("before" in filters or "after" in filters):
        pre += _list(filters.get("before"))
        post += _list(filters.get("after"))
    else:
        pre += _list(filters)
    # A decorated function can be passed directly as the handler or via before=.
    seen = set()
    for value, phase in ((before or replace, pre), (after, post), (handler, pre)):
        if value is None or id(value) in seen:
            continue
        seen.add(id(value))
        spec = getattr(value, "__hook_filters__", None)
        if spec:
            phase.extend(spec.get("positional") or ())
            pre.extend(spec.get("before") or ())
            post.extend(spec.get("after") or ())
    token = f"h{next(_sequence)}"
    _methods.setdefault(key, {})[token] = (
        int(50 if priority is None else priority), plugin, method,
        replace, before, after, pre, post)
    refresh()
    return UnhookId(token, plugin.id)


def remove(owner_id, handle):
    removed = False
    for token in _list(handle):
        for key, entries in list(_methods.items()):
            entry = entries.get(str(token))
            if entry and entry[1].id == owner_id:
                entries.pop(str(token))
                removed = True
                if not entries:
                    _methods.pop(key, None)
                break
    if removed:
        refresh()
    return removed


def clear(plugin_id):
    for key, entries in list(_methods.items()):
        for token, entry in list(entries.items()):
            if entry[1].id == plugin_id:
                entries.pop(token, None)
        if not entries:
            _methods.pop(key, None)
    for entries in (_observers, _pending):
        for token, entry in list(entries.items()):
            if entry[0].id == plugin_id:
                entries.pop(token, None)
    refresh()


def _validate_outgoing(value):
    # A bad edit must not skip the next plugin and let its command escape.
    if isinstance(value, _compat.SendMessageParams):
        if not isinstance(value.message, str) or not isinstance(value.peer, int):
            raise ValueError("invalid SendMessageParams")
        if not all(hasattr(value, key) for key in ("notify", "searchLinks", "scheduleDate")):
            raise ValueError("missing send options")
    elif isinstance(value, _compat.TLRPC.TL_messages_sendMessage):
        if not isinstance(value.message, str):
            raise ValueError("invalid message")
    else:
        return
    # Reject malformed data inside this handler's rollback boundary. Qt reads
    # a UTF-8 JSON string, so lone UTF-16 surrogates cannot cross the bridge.
    value.message.encode("utf-8")
    if value.entities is not None and not isinstance(value.entities, (list, tuple)):
        raise ValueError("invalid entities")
    if value.entities:
        for row in _compat.entities_to_list(value.entities):
            if (len(row) not in (3, 4) or not isinstance(row[0], str)
                    or not isinstance(row[1], int) or not isinstance(row[2], int)
                    or (len(row) == 4 and not isinstance(row[3], str))):
                raise ValueError("invalid entity")
            row[0].encode("utf-8")
            if len(row) == 4:
                row[3].encode("utf-8")


def invoke(key, receiver, args, original, peer=None):
    """Run before in descending priority, then unwind entered handlers in reverse."""
    entries = _methods.get(key)
    if not entries or host._safe_mode or key in _running.get():
        return original(*args)
    stack = []
    # Android methods may return void, false or a numeric request ID. Here
    # only a typed envelope can reach the original Desktop send operation.
    outgoing = key[0] in ("SendMessagesHelper", "ConnectionsManager")
    envelope = type(args[0]) if outgoing else None
    param = HookParam(None, receiver, args)
    scope = _running.set(_running.get() + (key,))
    try:
        for token, entry in sorted(list(entries.items()), key=lambda pair: -pair[1][0]):
            _, plugin, method, replace, before, after, pre, post = entry
            record = _owner(plugin)
            if not record or token not in entries:
                continue
            param.method = method
            # Keep partially edited outgoing requests out of the next handler
            # when a plugin raises. No copies on the normal no-listener path.
            rollback = None
            try:
                if all(_accept(rule, param) for rule in pre):
                    if outgoing:
                        rollback = copy.deepcopy(param.args)
                    elif key == ("SendMessagesHelper$SendMessageParams", "<init>"):
                        rollback = copy.deepcopy(vars(receiver))
                    if replace:
                        param.setResult(_compat.call_plugin(record, peer, replace, param))
                    elif before:
                        _compat.call_plugin(record, peer, before, param)
                    if isinstance(rollback, dict):
                        if not isinstance(param.args, (list, tuple)) or len(param.args) != len(args):
                            raise ValueError("invalid constructor arguments")
                        _validate_outgoing(receiver)
                    elif outgoing and param.returnEarly:
                        if not isinstance(param._result, envelope):
                            param._result = None
                        _validate_outgoing(param._result)
                    elif rollback is not None:
                        if (not isinstance(param.args, (list, tuple)) or len(param.args) != len(rollback)
                                or not isinstance(param.args[0], type(rollback[0]))):
                            raise ValueError("invalid method arguments")
                        _validate_outgoing(param.args[0])
            except BaseException:
                if isinstance(rollback, dict):
                    vars(receiver).clear()
                    vars(receiver).update(rollback)
                    param.args = _compat._ArrayList(args)
                elif rollback is not None:
                    param.args = rollback
                param.returnEarly = False
                param._result = param._throwable = None
                _problem(plugin.id, method.name)
            if after:
                stack.append((token, entry))
            if param.returnEarly:
                break
        if not param.returnEarly:
            param._result = original(*param.args)
        for token, entry in reversed(stack):
            _, plugin, param.method, _, _, after, _, conditions = entry
            record = _owner(plugin)
            if not record or token not in entries:
                continue
            saved = (param._result, param.args)
            throwable, early = param._throwable, param.returnEarly
            snapshot = None
            try:
                if all(_accept(rule, param, after=True) for rule in conditions):
                    if outgoing:
                        # The result often aliases args[0]. Roll them back together
                        # so the next handler observes the same request object.
                        saved = copy.deepcopy(saved)
                    elif key == ("SendMessagesHelper$SendMessageParams", "<init>"):
                        snapshot = copy.deepcopy(vars(receiver))
                    _compat.call_plugin(record, peer, after, param)
                    if snapshot is not None:
                        _validate_outgoing(receiver)
                    elif outgoing:
                        # An after-hook's request ID is not a request rewrite.
                        # It also cannot bring back an already consumed command.
                        if saved[0] is None or (param._result is not None
                                                and not isinstance(param._result, envelope)):
                            param._result = saved[0]
                        _validate_outgoing(param._result)
            except BaseException:
                if snapshot is not None:
                    vars(receiver).clear()
                    vars(receiver).update(snapshot)
                param._result, param.args = saved
                param._throwable, param.returnEarly = throwable, early
                _problem(plugin.id, param.method.name)
        return None if param.hasThrowable() else param.result
    finally:
        _running.reset(scope)


_running = ContextVar("active_desktop_sites", default=())


def _canonical(name):
    name = str(name).rsplit("$", 1)[-1]
    return name if name.startswith("TL_") else "TL_" + name


def _match(name, needle, substring):
    return (needle in name) if substring else (_canonical(needle) == name)


def _targets(name):
    ordered = []
    for plugin_id, table in list(host._request_hooks.items()):
        priorities = [priority for needle, (substring, priority) in list(table.items())
                      if _match(name, needle, substring)]
        if priorities:
            ordered.append((plugin_id, max(priorities)))
    return sorted(ordered, key=lambda x: -x[1])


def refresh():
    """Publish subscriptions once. Unused native hot paths need only an atomic load."""
    mask = 0
    if host._send_hooks or _targets(SEND_REQUEST):
        mask |= SEND
    if _targets(SEND_REQUEST):
        mask |= POST
    if _targets(TYPING_REQUEST):
        mask |= TYPING
    if _observers or any(_targets(name) for name in UPDATE_NAMES):
        mask |= INCOMING
    if host._menu_items:
        mask |= MENUS
    for clazz, method in list(_methods):
        if clazz.startswith("SendMessagesHelper"):
            mask |= SEND
        elif clazz == "ConnectionsManager":
            mask |= SEND | TYPING
        elif clazz in ("ChatActivity", "ProfileActivity"):
            mask |= SCREENS
        elif (clazz == "MessageObject" and method == "<init>") or method in ("processUpdateArray", "processUpdates", "processNewMessages",
                        "updateInterfaceWithMessages", "postNotificationName"):
            mask |= INCOMING
    base = host._base().BasePlugin
    if any(r.instance and type(r.instance).on_app_event is not base.on_app_event
           for r in list(host._records.values())):
        mask |= APP
    update = getattr(_extera, "set_hook_mask", None)
    if update:
        update(0 if host._safe_mode else mask)
    return 0 if host._safe_mode else mask


def _strategy(result):
    value = getattr(result, "strategy", result)
    value = getattr(value, "name", value)
    if isinstance(value, int) and not isinstance(value, bool):
        return {1: "CANCEL", 2: "MODIFY", 3: "MODIFY_FINAL"}.get(value, "DEFAULT")
    return str(value).upper() if isinstance(value, str) else "DEFAULT"


def dispatch(stage, account, value, dialog, name=None, error=None):
    """Follow the Android hook contract. One callback per plugin even for overlapping names."""
    method, slot = {
        "send": ("on_send_message_hook", "params"), "pre": ("pre_request_hook", "request"),
        "post": ("post_request_hook", "response"), "update": ("on_update_hook", "update"),
        "updates": ("on_updates_hook", "updates"),
    }[stage]
    ordered = (_targets(name) if name else sorted(list(host._send_hooks.items()), key=lambda x: -x[1]))
    modified = False
    for plugin_id, _ in ordered:
        record = host._records.get(plugin_id)
        if not current_generation() or host._safe_mode or not record or not record.instance or not record.enabled:
            continue
        if name:
            table = host._request_hooks.get(plugin_id, {})
            if not any(_match(name, key, values[0]) for key, values in list(table.items())):
                continue
        elif plugin_id not in host._send_hooks:
            continue
        try:
            fn = getattr(record.instance, method)
            if getattr(fn, "__func__", None) is getattr(host._base().BasePlugin, method):
                continue
            # A failing observer must not leak its edits into other commands.
            candidate = copy.deepcopy(value)
            if stage == "send" and isinstance(candidate.peer, _compat.DialogId):
                # Some plugins pass params straight into a plain threading.Thread.
                # Preserve the owner even where contextvars are not propagated.
                candidate.peer.origin = (plugin_id, record.instance_token)
                candidate.peer.self_id = _compat._self_ids.get(account)
            params = (account, candidate) if not name else (name, account, candidate)
            if stage == "post":
                params += (error,)
            result = _compat.call_plugin(record, dialog, fn, *params)
            strategy = _strategy(result)
            if strategy == "CANCEL":
                return "cancel", None
            if strategy in ("MODIFY", "MODIFY_FINAL"):
                replacement = getattr(result, slot, None)
                if replacement is None:
                    replacement = getattr(result, "result", None)
                next_value = replacement if replacement is not None else candidate
                if stage in ("pre", "send", "update", "updates") and not isinstance(next_value, type(value)):
                    raise ValueError(f"invalid {slot} replacement")
                if stage in ("send", "pre"):
                    _validate_outgoing(next_value)
                value = next_value
                modified = True
                if strategy == "MODIFY_FINAL":
                    break
        except BaseException:
            _problem(plugin_id, method)
    return ("modify" if modified else "default"), value
