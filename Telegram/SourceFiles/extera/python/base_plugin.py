import _compat
import sys
import threading
from enum import Enum
from typing import Any, Callable, List, Optional

import extera_host as _host
import desktop_hooks as _hooks
from desktop_hooks import (BaseHook, MethodHook, MethodReplacement, HookParam,
                           HookFilter, hook_filters, UnhookId, UnhookIdList)

XposedHook = MethodHook


class AppEvent:
    START, STOP, PAUSE, RESUME = "START", "STOP", "PAUSE", "RESUME"

    @staticmethod
    def from_java(event):
        value = str(event).removeprefix("app_").upper()
        return value if value in ("START", "STOP", "PAUSE", "RESUME") else None


class PluginError(Exception):
    def __init__(self, message, plugin_id=None):
        self.plugin_id = plugin_id
        super().__init__(message)



# Hooks

class HookStrategy(str, Enum):
    DEFAULT = "DEFAULT"
    NONE = DEFAULT
    CANCEL = "CANCEL"
    MODIFY = "MODIFY"
    MODIFY_FINAL = "MODIFY_FINAL"

    def __str__(self):
        return self.value

    @classmethod
    def _missing_(cls, value):
        # Older desktop plugins used the numeric enum.
        return {0: cls.DEFAULT, 1: cls.CANCEL, 2: cls.MODIFY, 3: cls.MODIFY_FINAL}.get(value)


class HookResult:
    def __init__(self, strategy: HookStrategy = HookStrategy.DEFAULT,
                 request: Any = None, response: Any = None,
                 update: Any = None, updates: Any = None, params: Any = None,
                 result: Any = None, error: Any = None):
        self.strategy = strategy
        self.request = request
        self.response = response
        self.update = update
        self.updates = updates
        self.params = params
        self.result = result
        self.error = error


# Menu

class MenuItemType(str, Enum):
    MESSAGE_CONTEXT_MENU = "message_context_menu"
    CHAT_CONTEXT = MESSAGE_CONTEXT_MENU
    MAIN_MENU = "main_menu"
    DRAWER_MENU = "drawer_menu"
    CHAT_ACTION_MENU = "chat_action_menu"
    PROFILE_ACTION_MENU = "profile_action_menu"

    def __str__(self):
        return self.value


class PluginsConstants:
    PYTHON = "python"
    SEND_MESSAGE_HOOK = _hooks.SEND_NAME
    MenuItemTypes = MenuItemType
    Strategy = HookStrategy

    class Xposed:
        BEFORE_HOOKED_METHOD = "before_hooked_method"
        AFTER_HOOKED_METHOD = "after_hooked_method"
        REPLACE_HOOKED_METHOD = "replace_hooked_method"
        HOOK_FILTERS = "__hook_filters__"


class MenuItemData:
    def __init__(self, menu_type: MenuItemType, text: str,
                 on_click: Optional[Callable[[dict], None]] = None,
                 item_id: Optional[str] = None, icon: Optional[str] = None,
                 subtext: Optional[str] = None,
                 condition: Optional[str] = None, priority: int = 0,
                 **kwargs):
        self.menu_type = menu_type
        self.text = text
        self.on_click = on_click
        self.item_id = item_id
        self.icon = icon
        self.subtext = subtext
        self.condition = condition
        self.priority = priority
        self.on_long_click = kwargs.get('on_long_click')


# Plugin

class _PluginLogger:
    def __init__(self, plugin):
        self.plugin = plugin

    def _write(self, level, message, args):
        text = str(message)
        if args:
            try:
                text %= args
            except (TypeError, ValueError):
                text = " ".join(map(str, (text, *args)))
        self.plugin.log(f"[{level}] {text}")

    def debug(self, message, *args):
        self._write("DEBUG", message, args)

    def info(self, message, *args):
        self._write("INFO", message, args)

    def warning(self, message, *args):
        self._write("WARNING", message, args)

    def error(self, message, *args):
        self._write("ERROR", message, args)

    exception = error


class BasePlugin:
    def __init__(self):
        self.id: str = ""
        self.name: str = ""
        self.error_message: Optional[str] = None

    def __getattr__(self, item):
        # id / version / author ... come from the plugin file's own header
        names = {
            "version": "__version__", "author": "__author__",
            "description": "__description__", "icon": "__icon__",
            "min_version": "__min_version__", "app_version": "__app_version__",
            "sdk_version": "__sdk_version__", "plugin_id": "__id__",
            "plugin_name": "__name__", "id": "__id__", "name": "__name__",
        }
        key = names.get(item)
        if not key:
            raise AttributeError(item)
        # exteraGram fills these from the header; a missing one is None there.
        module = sys.modules.get(type(self).__module__)
        return vars(module).get(key) if module is not None else None

    def on_plugin_load(self):
        pass

    def on_plugin_unload(self):
        pass

    def on_app_event(self, event_type):
        pass

    @property
    def client(self):
        if "_client_override" in self.__dict__:
            return self.__dict__["_client_override"]
        from client_utils import get_client
        return get_client()

    @client.setter
    def client(self, value):
        self.__dict__["_client_override"] = value

    @client.deleter
    def client(self):
        self.__dict__.pop("_client_override", None)

    @property
    def stop_event(self):
        """For cooperative cancellation of a plugin's own worker threads."""
        event = self.__dict__.get("_desktop_stop_event")
        if event is None:
            event = self.__dict__.setdefault("_desktop_stop_event", threading.Event())
        return event

    def log_exception(self, msg, exception=None):
        self.log(str(msg) if exception is None else f"{msg}: {exception!r}")

    def register_cleanup(self, callback):
        if not callable(callback):
            raise TypeError("cleanup must be callable")
        self.__dict__.setdefault("_desktop_cleanups", []).append(callback)
        return callback

    def create_settings(self) -> List[Any]:
        return []

    def get_setting(self, key: str, default: Any = None) -> Any:
        return _host.get_setting(self.id, key, default)

    def set_setting(self, key: str, value: Any, reload_settings: bool = False):
        with _host._lock:
            record = _host._records.get(self.id)
            if record and record.instance is self:
                _host.set_setting(self.id, key, value, reload_settings)

    def export_settings(self) -> dict:
        return _host.export_settings(self.id)

    def import_settings(self, data: dict, reload_settings: bool = True):
        with _host._lock:
            record = _host._records.get(self.id)
            if record and record.instance is self:
                _host.import_settings(self.id, data, reload_settings)

    def add_on_send_message_hook(self, priority: int = 0):
        if _hooks._owner(self):
            _host.add_send_hook(self.id, priority)

    def remove_on_send_message_hook(self):
        if _hooks._owner(self):
            _host.remove_send_hook(self.id)

    def add_hook(self, name: str, match_substring: bool = False,
                 priority: int = 0):
        if name in (_hooks.SEND_NAME, "on_send_message_hook") and not match_substring:
            return self.add_on_send_message_hook(priority)
        if _hooks._owner(self):
            _host.add_request_hook(self.id, name, match_substring, priority)

    def remove_hook(self, name: str):
        if name in (_hooks.SEND_NAME, "on_send_message_hook"):
            return self.remove_on_send_message_hook()
        if _hooks._owner(self):
            _host.remove_request_hook(self.id, name)

    def on_send_message_hook(self, account: int, params: Any) -> HookResult:
        return HookResult()

    def pre_request_hook(self, request_name: str, account: int,
                         request: Any) -> HookResult:
        return HookResult()

    def post_request_hook(self, request_name: str, account: int,
                          response: Any, error: Any) -> HookResult:
        return HookResult()

    def on_update_hook(self, update_name: str, account: int,
                       update: Any) -> HookResult:
        return HookResult()

    def on_updates_hook(self, container_name: str, account: int,
                        updates: Any) -> HookResult:
        return HookResult()

    def add_menu_item(self, menu_item_data, text=None, **options):
        if not _hooks._owner(self):
            return None
        if text is not None:
            menu_item_data = MenuItemData(menu_item_data, text, **options)
        return _host.add_menu_item(self.id, menu_item_data)

    def remove_menu_item(self, menu_item_id: str) -> bool:
        return bool(_hooks._owner(self) and _host.remove_menu_item(self.id, menu_item_id))

    def hook_method(self, method=None, handler=None, priority=50, filters=None,
                    before=None, after=None, before_filters=None, after_filters=None, *,
                    method_or_constructor=None, xposed_hook=None, hook=None):
        if method is None:
            method = method_or_constructor
        if handler is None:
            handler = xposed_hook if xposed_hook is not None else hook
        return _hooks.register(self, method, handler, priority, filters, before, after,
                               before_filters, after_filters)

    def hook_all_methods(self, clazz=None, method_name=None, handler=None, priority=50,
                         filters=None, before=None, after=None, before_filters=None,
                         after_filters=None, *, hook_class=None, xposed_hook=None, hook=None):
        owner = clazz if clazz is not None else hook_class
        token = self.hook_method((owner, method_name), handler, priority, filters, before,
                                 after, before_filters, after_filters,
                                 xposed_hook=xposed_hook, hook=hook)
        return UnhookIdList([token] if token else [])

    def hook_all_constructors(self, clazz=None, handler=None, priority=50, *args, **kwargs):
        return self.hook_all_methods(clazz, "<init>", handler, priority, *args, **kwargs)

    def unhook_method(self, unhook=None, *, unhook_obj=None):
        if _hooks._owner(self):
            return _hooks.remove(self.id, unhook if unhook is not None else unhook_obj)
        return False

    @property
    def logger(self):
        if "_logger" not in self.__dict__:
            self._logger = _PluginLogger(self)
        return self._logger

    @logger.setter
    def logger(self, value):
        self._logger = value

    def log(self, message: Any):
        _host.log(f"[{self.id}] {message}")


def __getattr__(name):
    # Any SDK name a plugin imports resolves to a harmless stand-in, so one
    # missing helper does not stop the whole plugin from loading.
    if name.startswith("__") and name.endswith("__"):
        raise AttributeError(name)
    return _compat.Stub(__name__ + "." + name)
