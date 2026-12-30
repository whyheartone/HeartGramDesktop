import math
import _compat
from typing import Any, Callable, List, Optional

_registered = {}


# Items

class _Item:
    kind = "item"

    def __init__(self, **kwargs):
        for key, value in kwargs.items():
            setattr(self, key, value)

    def __getattr__(self, item):
        if item.startswith("__"):
            raise AttributeError(item)
        return None


class Header(_Item):
    kind = "header"

    def __init__(self, text: str = "", **kwargs):
        super().__init__(text=text, **kwargs)


class Divider(_Item):
    kind = "divider"

    def __init__(self, text: Optional[str] = None, **kwargs):
        super().__init__(text=text, **kwargs)


class Switch(_Item):
    kind = "switch"

    def __init__(self, key: str = "", text: str = "", default: bool = False,
                 subtext: Optional[str] = None, icon: Optional[str] = None,
                 on_change: Optional[Callable[[bool], None]] = None,
                 on_long_click=None, link_alias=None, **kwargs):
        super().__init__(on_long_click=on_long_click, link_alias=link_alias,
                         key=key, text=text, default=default, subtext=subtext,
                         icon=icon, on_change=on_change, **kwargs)


class Selector(_Item):
    kind = "selector"

    def __init__(self, key: str = "", text: str = "", default: int = 0,
                 items: Optional[List[str]] = None, subtext=None, icon: Optional[str] = None,
                 on_change: Optional[Callable[[int], None]] = None,
                 on_long_click=None, link_alias=None, **kwargs):
        if callable(icon) and on_change is None:  # Older PC order: items, icon, change.
            subtext, icon, on_change = None, subtext, icon
        super().__init__(key=key, text=text, default=default, subtext=subtext,
                         on_long_click=on_long_click, link_alias=link_alias,
                         items=list(items or []), icon=icon,
                         on_change=on_change, **kwargs)


class Input(_Item):
    kind = "input"

    def __init__(self, key: str = "", text: str = "", default: str = "",
                 subtext: Optional[str] = None, icon: Optional[str] = None,
                 on_change: Optional[Callable[[str], None]] = None,
                 on_long_click=None, link_alias=None, **kwargs):
        super().__init__(on_long_click=on_long_click, link_alias=link_alias,
                         key=key, text=text, default=default, subtext=subtext,
                         icon=icon, on_change=on_change, **kwargs)


class EditText(_Item):
    kind = "edit_text"

    def __init__(self, key: str = "", hint: str = "", default: str = "",
                 multiline: bool = False, max_length: int = 0, mask=None,
                 on_change: Optional[Callable[[str], None]] = None, **kwargs):
        if callable(mask) and on_change is None:
            mask, on_change = None, mask
        super().__init__(key=key, hint=hint, default=default, mask=mask,
                         multiline=multiline, max_length=max_length,
                         on_change=on_change, **kwargs)


class Text(_Item):
    kind = "text"

    def __init__(self, text: str = "", subtext: Optional[str] = None, icon: Optional[str] = None,
                 accent: bool = False, red: bool = False, on_click=None,
                 on_long_click=None, create_sub_fragment=None, link_alias=None, **kwargs):
        if isinstance(icon, bool) or callable(red):  # Legacy desktop positional layout.
            subtext, icon, accent, red, on_click, create_sub_fragment, on_long_click = (
                on_click, subtext, bool(icon), accent, red, on_long_click, None)
        super().__init__(text=text, icon=icon, accent=accent, red=red, subtext=subtext,
                         on_click=on_click, on_long_click=on_long_click, link_alias=link_alias,
                         create_sub_fragment=create_sub_fragment, **kwargs)


class Slider(_Item):
    kind = "slider"

    def __init__(self, key, text, default=0, min=0, max=100, step=1,
                 subtext=None, icon=None, on_change=None, on_long_click=None, link_alias=None, **kwargs):
        super().__init__(key=key, text=text, default=default, min=min,
                         max=max, step=step, subtext=subtext, icon=icon,
                         on_change=on_change, on_long_click=on_long_click, link_alias=link_alias, **kwargs)

    def normalize(self, value):
        lo, hi, step, default = map(float, (self.min, self.max, self.step, self.default))
        if (not all(map(math.isfinite, (lo, hi, step, default))) or lo >= hi or step <= 0
                or (hi - lo) / step > 2147483647):
            raise ValueError("Invalid slider range")
        try:
            number = float(value)
        except (ValueError, TypeError, OverflowError):
            number = default
        number = min(hi, max(lo, number if math.isfinite(number) else default))
        number = min(hi, lo + step * math.floor((number - lo) / step + 0.5))
        return int(number) if all(x.is_integer() for x in (lo, hi, step)) else number


class Custom(_Item):
    kind = "custom"


class SimpleSettingFactory:
    def __init__(self, *args, **kwargs):
        pass

    def __getattr__(self, item):
        return lambda *args, **kwargs: None


# Bridge

def register_items(plugin_id, items, page, window, token):
    _registered.setdefault(plugin_id, {})[(window, tuple(page))] = (token, list(items))


def unregister_items(plugin_id):
    _registered.pop(plugin_id, None)


def unregister_page(plugin_id, page, window):
    pages = _registered.get(plugin_id)
    if pages is not None:
        pages.pop((window, tuple(page)), None)
        if not pages:
            unregister_items(plugin_id)


def find_item(plugin_id, index, page=(), window="", token=None):
    entry = _registered.get(plugin_id, {}).get((window, tuple(page)))
    if not entry or (token is not None and token != entry[0]):
        return None
    items = entry[1]
    return items[index] if 0 <= index < len(items) else None


def describe(item, index):
    kind = getattr(item, "kind", None)
    if kind is None or kind == "custom":
        return None
    data = {"index": index, "kind": kind}
    for key in ("text", "subtext", "key", "default", "items", "hint",
                "multiline", "max_length", "accent", "red", "icon", "min", "max", "step"):
        value = getattr(item, key, None)
        if value is not None:
            data[key] = value if not callable(value) else None
    data["clickable"] = callable(getattr(item, "on_click", None))
    data["long_clickable"] = callable(getattr(item, "on_long_click", None))
    data["submenu"] = callable(getattr(item, "create_sub_fragment", None))
    return data


def __getattr__(name):
    # Any SDK name a plugin imports resolves to a harmless stand-in, so one
    # missing helper does not stop the whole plugin from loading.
    if name.startswith("__") and name.endswith("__"):
        raise AttributeError(name)
    return _compat.Stub(__name__ + "." + name)
