import hashlib
import json
import os
import sys
import tempfile
import threading
import traceback
import types
import uuid

import _extera
import _compat
import desktop_hooks as _hooks
import desktop_events as _events
from plugin_analyzer import read_metadata

PLUGINS_DIR = ""
SETTINGS_DIR = ""
_lock = threading.RLock()
_records = {}
_send_hooks = {}
_request_hooks = {}
_menu_items = {}
_settings_cache = {}
_safe_mode = False

# Log

def log(message):
    try:
        _extera.log(str(message))
    except Exception:
        pass


# Settings storage

def _settings_path(plugin_id):
    return os.path.join(SETTINGS_DIR, plugin_id + ".json")


def _load_settings(plugin_id):
    if plugin_id in _settings_cache:
        return _settings_cache[plugin_id]
    data = {}
    try:
        with open(_settings_path(plugin_id), encoding="utf-8") as f:
            data = json.load(f)
            if not isinstance(data, dict):
                data = {}
    except Exception:
        data = {}
    _settings_cache[plugin_id] = data
    return data


def _write_atomic(path, data):
    directory = os.path.dirname(path)
    os.makedirs(directory, exist_ok=True)
    temp = tempfile.NamedTemporaryFile(dir=directory, delete=False)
    try:
        with temp:
            temp.write(data)
        os.replace(temp.name, path)
    finally:
        if os.path.exists(temp.name):
            os.unlink(temp.name)


def _save_settings(plugin_id, values):
    data = json.dumps(values, ensure_ascii=False, allow_nan=False).encode("utf-8")
    _write_atomic(_settings_path(plugin_id), data)
    _settings_cache[plugin_id] = values


def get_setting(plugin_id, key, default=None):
    # Petpet registers all three actions at load time. Keep desktop's
    # defaults consistent in its settings, callbacks and menu previews.
    if plugin_id == "petpet" and key in ("enable_chat_menu", "enable_profile_menu"):
        default = False
    with _lock:
        return _load_settings(plugin_id).get(key, default)


def set_setting(plugin_id, key, value, reload_settings=False):
    with _lock:
        values = dict(_load_settings(plugin_id))
        values[key] = value
        _save_settings(plugin_id, values)
    if reload_settings:
        _extera.settings_changed(plugin_id)


def export_settings(plugin_id):
    with _lock:
        return dict(_load_settings(plugin_id))


def import_settings(plugin_id, data, reload_settings=True):
    with _lock:
        _save_settings(plugin_id, dict(data or {}))
    if reload_settings:
        _extera.settings_changed(plugin_id)


# Registrations

def add_send_hook(plugin_id, priority=0):
    _send_hooks[plugin_id] = int(priority or 0)
    _hooks.refresh()


def remove_send_hook(plugin_id):
    _send_hooks.pop(plugin_id, None)
    _hooks.refresh()


def add_request_hook(plugin_id, name, match_substring, priority):
    if not isinstance(name, str) or not name.strip():
        raise ValueError("empty hook name")
    table = _request_hooks.setdefault(plugin_id, {})
    key = name.strip()
    priority = int(priority or 0)
    accepted = (_hooks.SEND_REQUEST, _hooks.TYPING_REQUEST, *_hooks.READ_REQUESTS, *_hooks.UPDATE_NAMES)
    if not any(_hooks._match(name, key, match_substring) for name in accepted):
        _hooks._unsupported(plugin_id, key[:100])
        return
    table[key] = (bool(match_substring), max(priority, table.get(key, (False, priority))[1]))
    _hooks.refresh()


def remove_request_hook(plugin_id, name):
    table = _request_hooks.get(plugin_id, {})
    table.pop(str(name).strip(), None)
    if not table:
        _request_hooks.pop(plugin_id, None)
    _hooks.refresh()


def add_menu_item(plugin_id, data):
    item_id = data.item_id or (plugin_id + ":" + uuid.uuid4().hex[:8])
    item_id = str(item_id)
    while item_id in _menu_items and _menu_items[item_id][0] != plugin_id:
        item_id = plugin_id + ":" + item_id
    _menu_items[item_id] = (plugin_id, data, uuid.uuid4().hex)
    _hooks.refresh()
    return item_id


def remove_menu_item(plugin_id, item_id):
    entry = _menu_items.get(item_id)
    if entry and entry[0] == plugin_id:
        del _menu_items[item_id]
        _hooks.refresh()
        return True
    return False


def _clear_plugin(plugin_id):
    _send_hooks.pop(plugin_id, None)
    _request_hooks.pop(plugin_id, None)
    for item_id in [k for k, v in _menu_items.items() if v[0] == plugin_id]:
        del _menu_items[item_id]
    _hooks.clear(plugin_id)
    for module_name in ("android_utils", "client_utils"):
        module = sys.modules.get(module_name)
        if module:
            module._cancel_tasks(plugin_id)
    alerts = sys.modules.get("ui.alert")
    if alerts:
        alerts.unregister(plugin_id)


# Loading

class Record:
    def __init__(self, path, meta, enabled=True):
        self.path = path
        self.meta = meta
        self.id = meta["id"]
        self.enabled = enabled
        self.module = None
        self.instance = None
        self.error = None
        self.unsupported = []
        self.instance_token = None

    def info(self):
        return {
            "id": self.id,
            "name": self.meta.get("name", self.id),
            "description": self.meta.get("description", ""),
            "author": self.meta.get("author", ""),
            "version": self.meta.get("version", ""),
            "icon": self.meta.get("icon", ""),
            "enabled": self.enabled,
            "loaded": self.instance is not None,
            "unsupported_hooks": list(self.unsupported),
            "error": self.error,
            "has_settings": self._has_settings(),
            "path": self.path,
        }

    def _has_settings(self):
        if not self.instance:
            return False
        method = type(self.instance).create_settings
        return method is not _base().BasePlugin.create_settings


def _base():
    import base_plugin
    return base_plugin


def _state_path():
    return os.path.join(SETTINGS_DIR, "_state.json")


def _load_state(*, writing=False):
    try:
        with open(_state_path(), encoding="utf-8") as f:
            state = json.load(f)
        if isinstance(state, dict) and all(isinstance(v, bool) for v in state.values()):
            return state
        log("Invalid plugin state, keeping plugins disabled")
    except FileNotFoundError:
        return {}
    except (OSError, ValueError) as error:
        if writing and isinstance(error, OSError):
            raise
        log(f"Cannot read plugin state: {error}")
    # Missing means first run. Corrupt must never re-enable disabled plugins.
    return None


def is_enabled(plugin_id):
    record = _records.get(plugin_id)
    if record:
        return record.enabled
    state = _load_state()
    return state is not None and state.get(plugin_id, True)


def _set_enabled_state(plugin_id, enabled):
    state = _load_state(writing=True)
    if state is None:
        # Only an explicit toggle repairs invalid JSON. Preserve other switches.
        state = {key: record.enabled for key, record in _records.items()}
    state[plugin_id] = bool(enabled)
    _write_atomic(_state_path(), json.dumps(state).encode("utf-8"))
    _records[plugin_id].enabled = bool(enabled)


def _instantiate(record, source=None):
    base = _base()
    module = types.ModuleType("plugin_" + record.id)
    module.__file__ = record.path
    record.module = module
    sys.modules[module.__name__] = module
    if record.id not in sys.modules:
        sys.modules[record.id] = module
    if source is None:
        with open(record.path, "rb") as f:
            source = f.read()
    exec(compile(source.decode("utf-8-sig"), record.path, "exec"), module.__dict__)
    plugin_class = None
    for value in list(module.__dict__.values()):
        if (isinstance(value, type)
                and issubclass(value, base.BasePlugin)
                and value is not base.BasePlugin
                and value.__module__ == module.__name__):
            plugin_class = value
    if plugin_class is None:
        raise RuntimeError("No BasePlugin subclass found")
    instance = plugin_class()
    instance.id = record.id
    instance.name = record.meta.get("name", record.id)
    record.instance = instance


def allow_source_import(name, path):
    # A standalone library can also have the .plugin suffix. Do not retry
    # a disabled plugin as such a library, even under a different filename.
    if _safe_mode or (name in _records and not _records[name].enabled):
        return False
    candidate = os.path.normcase(path)
    return not any(not r.enabled and os.path.normcase(r.path) == candidate
                   for r in _records.values())


def module_for(plugin_id):
    """The loaded module of another plugin (import zwylib), created on demand."""
    record = _records.get(plugin_id)
    if _safe_mode or record is None or not record.enabled:
        return None
    if record.module is None:
        try:
            _instantiate(record)
        except BaseException:
            _deactivate(record)
            log(f"[{plugin_id}] import by another plugin failed:\n"
                f"{traceback.format_exc(limit=4)}")
            return None
    return record.module


def _activate(record, source=None):
    record.error = None
    try:
        if record.instance is None:
            _instantiate(record, source)
        record.unsupported.clear()
        record.instance_token = uuid.uuid4().hex
        _compat.call_plugin(record, None, record.instance.on_plugin_load)
        _hooks.refresh()
        log(f"plugin {record.id} loaded")
    except BaseException:
        record.error = traceback.format_exc(limit=6)
        _deactivate(record)
        log(f"plugin {record.id} failed:\n{record.error}")


def _deactivate(record):
    if record.instance is not None:
        _events.drop_updates()
        try:
            _compat.call_plugin(record, None, record.instance.on_plugin_unload)
        except BaseException:
            log(f"plugin {record.id} unload failed:\n{traceback.format_exc(limit=4)}")
        # Signal even if on_plugin_unload failed. A stale worker obtaining
        # stop_event for the first time after unload must see it set.
        _base().BasePlugin.stop_event.fget(record.instance).set()
        for fn in reversed(record.instance.__dict__.pop("_desktop_cleanups", [])):
            try:
                _compat.call_plugin(record, None, fn)
            except BaseException:
                _hooks._problem(record.id, "cleanup")
    record.instance = None
    _clear_plugin(record.id)
    record.instance_token = None
    settings = sys.modules.get("ui.settings")
    if settings is not None:
        settings.unregister_items(record.id)
    if record.module is not None:
        for name in ("plugin_" + record.id, record.id):
            if sys.modules.get(name) is record.module:
                sys.modules.pop(name)
        record.module = None


def load_all():
    # Resolve imports by metadata even if a dependency sorts after its consumer.
    state = _load_state()
    for name in sorted(os.listdir(PLUGINS_DIR)) if os.path.isdir(PLUGINS_DIR) else []:
        if not name.endswith(".plugin"):
            continue
        path = os.path.join(PLUGINS_DIR, name)
        try:
            meta, _ = read_metadata(path)
        except Exception as e:
            log(f"bad plugin file {name}: {e}")
            continue
        enabled = state is not None and state.get(meta["id"], True)
        record = Record(path, meta, enabled)
        _records[record.id] = record
    if not _safe_mode:
        for record in list(_records.values()):
            if record.enabled:
                _activate(record)


# Dispatch

def _send_hook(args):
    return _events.send(args)


def _settings_closed(args):
    import ui.settings as settings
    settings.unregister_page(args["id"], args.get("page", ()), args.get("window", ""))


def _settings_items(plugin_id, page=(), window="", parent_token=None):
    record = _records.get(plugin_id)
    if not record or not record.instance:
        return []
    import ui.settings as settings
    try:
        create = record.instance.create_settings
        if page:
            parent = settings.find_item(plugin_id, page[-1], page[:-1], window, parent_token)
            create = getattr(parent, "create_sub_fragment", None)
            if not callable(create):
                return []
        # A stale submenu request must not invalidate the current page.
        settings.unregister_page(plugin_id, page, window)
        items = list(_compat.call_plugin(record, None, create) or [])
    except BaseException:
        log(f"[{plugin_id}] create_settings failed:\n{traceback.format_exc(limit=4)}")
        return []
    token = uuid.uuid4().hex
    settings.register_items(plugin_id, items, page, window, token)
    result = []
    for index, item in enumerate(items):
        data = settings.describe(item, index)
        if data is None:
            continue
        if "key" in data and data["key"]:
            data["value"] = get_setting(plugin_id, data["key"], data.get("default"))
        if isinstance(item, settings.Slider):
            try:
                data["value"] = item.normalize(data.get("value"))
            except (TypeError, ValueError, OverflowError):
                log(f"[{plugin_id}] invalid slider {index}")
                continue
        data["token"] = token
        result.append(data)
    return result


def _menu_type(value):
    name = str(getattr(value, "value", value)).lower()
    return {"main_menu": "drawer_menu", "chat_context": "message_context_menu"}.get(name, name)


_PETPET_MENU_SWITCHES = {
    "message_context_menu": "enable_message_menu",
    "chat_action_menu": "enable_chat_menu",
    "profile_action_menu": "enable_profile_menu",
}


def _menu_visible(plugin_id, menu_type):
    if plugin_id != "petpet":
        return True
    key = _PETPET_MENU_SWITCHES.get(menu_type)
    return not key or bool(get_setting(plugin_id, key, True))


def _menu_list(args):
    if _safe_mode:
        return []
    wanted = _menu_type(args.get("type"))
    context = _events.menu_context(args.get("context") or {}, wanted, preview=True)
    result = []
    for item_id, (plugin_id, data, token) in list(_menu_items.items()):
        record = _records.get(plugin_id)
        if (not record or not record.instance or _menu_type(data.menu_type) != wanted
                or not _menu_visible(plugin_id, wanted)):
            continue
        try:
            if not _hooks.matches(data.condition, context):
                continue
            text = (_compat.call_plugin(record, context["peer"], data.text)
                    if callable(data.text) else data.text)
            if text:
                result.append({"id": item_id, "token": token, "text": str(text), "subtext": str(data.subtext or ""),
                               "priority": int(data.priority or 0)})
        except BaseException:
            _hooks._problem(plugin_id, "menu item")
    result.sort(key=lambda x: -x["priority"])
    return result


def _menu_click(args):
    entry = _menu_items.get(args.get("id"))
    if not entry or not entry[1].on_click or _safe_mode or args.get("token", entry[2]) != entry[2]:
        return False
    record = _records.get(entry[0])
    if not record or not record.instance:
        return False
    menu_type = _menu_type(entry[1].menu_type)
    if not _menu_visible(entry[0], menu_type):
        return False
    context = _events.menu_context(args.get("context") or {}, menu_type)
    # Bind the selected action only. Other plugins can observe the message
    # constructor, but must not inherit the selected plugin's reply lifetime.
    peer = context["peer"]
    peer.origin = (record.id, record.instance_token)
    peer.self_id = _compat._self_ids.get(peer.account)
    if not _hooks.matches(entry[1].condition, context):
        return False
    try:
        _compat.call_plugin(record, context["peer"], entry[1].on_click, context)
    except BaseException:
        _hooks._problem(entry[0], "menu click")
        return False
    return True


def _install(args):
    path = args["path"]
    meta, source = read_metadata(path, expected_hash=args.get("sha256") or "")
    key = meta["id"]
    old = _records.get(key)
    target = old.path if old else os.path.join(PLUGINS_DIR, key + ".plugin")
    destination = os.path.normcase(os.path.abspath(target))
    same_file = os.path.normcase(os.path.abspath(path)) == destination
    if not old and ((not same_file and os.path.exists(target)) or any(
            os.path.normcase(other.id) == os.path.normcase(key)
            or os.path.normcase(os.path.abspath(other.path)) == destination
            for other in _records.values())):
        raise ValueError("Plugin filename already in use")
    if not same_file:
        _write_atomic(target, source)
    if old:
        _deactivate(old)
    record = Record(target, meta, enabled=is_enabled(key))
    _records[key] = record
    if record.enabled and not _safe_mode:
        _activate(record, source)
        _events.app("START", record)
    return record.info()


def _delete(args):
    record = _records.get(args["id"])
    if not record:
        return False
    try:
        os.remove(record.path)
    except FileNotFoundError:
        pass
    _deactivate(record)
    del _records[record.id]
    return True


def _set_safe_mode(args):
    global _safe_mode
    paused = bool(args["enabled"])
    if paused != _safe_mode:
        if paused:
            _events.app("STOP")
        _safe_mode = paused
        for record in list(_records.values()):
            if paused:
                _deactivate(record)
            elif record.enabled:
                _activate(record)
        if not paused:
            _events.app("START")
        _hooks.refresh()
    return True


def _set_enabled(args):
    record = _records.get(args["id"])
    if not record:
        return None
    _set_enabled_state(record.id, args["enabled"])
    if not args["enabled"] or _safe_mode:
        _deactivate(record)
        record.error = None
    elif record.instance is None:
        _activate(record)
        _events.app("START", record)
    return record.info()


def _control(args):
    import ui.settings as settings
    record = _records.get(args["id"])
    if _safe_mode or not record or not record.instance:
        return None
    return settings.find_item(record.id, args["index"], args.get("page", ()),
                              args.get("window", ""), args.get("token"))


def _setting_changed(args):
    import ui.settings as settings
    plugin_id = args["id"]
    item = _control(args)
    if item is None:
        return False
    key = getattr(item, "key", None)
    value = args.get("value")
    if isinstance(item, settings.Slider):
        value = item.normalize(value)
    if key:
        try:
            set_setting(plugin_id, key, value)
        except BaseException:
            _extera.settings_changed(plugin_id)
            raise
    callback = getattr(item, "on_change", None)
    if callback:
        try:
            _compat.call_plugin(_records[plugin_id], None, callback, value)
        except BaseException:
            log(f"[{plugin_id}] on_change failed:\n{traceback.format_exc(limit=4)}")
    return True


def _setting_click(args):
    plugin_id = args["id"]
    item = _control(args)
    action = "on_long_click" if args.get("long_click") else "on_click"
    callback = getattr(item, action, None)
    if not callback:
        return False
    try:
        _compat.call_plugin(_records[plugin_id], None, _compat.call_listener,
                            callback, _compat.Stub("view"))
    except BaseException:
        log(f"[{plugin_id}] on_click failed:\n{traceback.format_exc(limit=4)}")
    return True


def _alert_click(args):
    if _safe_mode:
        return False
    import ui.alert as alert
    alert.dispatch(args["id"], args["which"])
    return True


def _metadata(args):
    meta, source = read_metadata(args["path"])
    return {**meta, "sha256": hashlib.sha256(source).hexdigest()}


def _analyze(args):
    import plugin_analyzer
    return plugin_analyzer.analyze(args["path"], args.get("lang", "ru"))


def _init(args):
    global PLUGINS_DIR, SETTINGS_DIR, _safe_mode
    PLUGINS_DIR = args["plugins"]
    SETTINGS_DIR = args["settings"]
    _safe_mode = bool(args.get("safe_mode"))
    _compat.install(os.path.join(os.path.dirname(PLUGINS_DIR), "storage"))
    if PLUGINS_DIR not in sys.path:
        sys.path.insert(0, PLUGINS_DIR)
    os.makedirs(PLUGINS_DIR, exist_ok=True)
    os.makedirs(SETTINGS_DIR, exist_ok=True)
    load_all()
    _events.app("START")
    return [r.info() for r in _records.values()]


def _shutdown(args):
    _events.app("STOP")
    for record in list(_records.values()):
        _deactivate(record)
    _compat._known_users.clear()
    _compat._known_documents.clear()
    _compat._self_ids.clear()
    _compat._UserConfig.selectedAccount = -1
    return True


_METHODS = {
    "init": _init,
    "active_account": _events.active_account,
    "shutdown": _shutdown,
    "list": lambda args: [r.info() for r in _records.values()],
    "send_hook": _send_hook,
    "typing_hook": _events.typing,
    "request_pending": _events.request_pending,
    "request_callback": _events.request_callback,
    "request_post": _events.post,
    "update_event": _events.update,
    "queue_update": _events.queue_update,
    "drop_updates": lambda args: _events.drop_updates(),
    "screen_event": _events.screen,
    "app_event": lambda args: _events.app(args["event"]),
    "settings": lambda args: _settings_items(args["id"], args.get("page", ()),
                                             args.get("window", ""), args.get("parent_token")),
    "settings_closed": _settings_closed,
    "setting_changed": _setting_changed,
    "setting_click": _setting_click,
    "alert_click": _alert_click,
    "menu_list": _menu_list,
    "menu_click": _menu_click,
    "install": _install,
    "delete": _delete,
    "set_enabled": _set_enabled,
    "set_safe_mode": _set_safe_mode,
    "metadata": _metadata,
    "analyze": _analyze,
}


def dispatch(method, payload):
    try:
        args = json.loads(payload) if payload else {}
        with _lock:
            result = _METHODS[method](args)
        return json.dumps({"ok": True, "result": result}, ensure_ascii=False)
    except BaseException:
        error = traceback.format_exc(limit=6)
        log(f"dispatch {method} failed:\n{error}")
        return json.dumps({"ok": False, "error": error}, ensure_ascii=False)
