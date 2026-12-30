import _compat
import itertools
import json
from typing import Any, Callable, List, Optional

import _extera

_counter = itertools.count(1)
_builders = {}


class AlertDialogBuilder:
    ALERT_TYPE_MESSAGE = 0
    ALERT_TYPE_SPINNER = 1
    ALERT_TYPE_LOADING = 2
    BUTTON_POSITIVE = -1
    BUTTON_NEGATIVE = -2
    BUTTON_NEUTRAL = -3

    def __init__(self, context: Any = None, progress_style: int = 0, *args):
        self._id = None
        self._title = ""
        self._message = ""
        self._buttons = {}
        self._items = []
        self._items_listener = None
        self._shown = False

    def set_title(self, title: str):
        self._title = str(title or "")
        return self

    def set_message(self, message: str):
        self._message = str(message or "")
        return self

    def _button(self, which, text, listener):
        self._buttons[which] = (str(text or ""), listener)
        return self

    def set_positive_button(self, text: str, listener: Optional[Callable] = None):
        return self._button(self.BUTTON_POSITIVE, text, listener)

    def set_negative_button(self, text: str, listener: Optional[Callable] = None):
        return self._button(self.BUTTON_NEGATIVE, text, listener)

    def set_neutral_button(self, text: str, listener: Optional[Callable] = None):
        return self._button(self.BUTTON_NEUTRAL, text, listener)

    def set_items(self, items: List[str], listener: Optional[Callable] = None,
                  *args):
        self._items = [str(x) for x in items]
        self._items_listener = listener
        return self

    def show(self):
        if self._shown:
            return self
        self._id = next(_counter)
        self._origin = _compat._invocation.get()
        self._dispatch = _compat.bind_callback(_compat.call_listener)
        _builders[self._id] = self
        payload = {
            "id": self._id,
            "title": self._title,
            "message": self._message,
            "items": self._items,
            "buttons": [
                {"which": which, "text": text}
                for which, (text, _) in sorted(self._buttons.items())
            ],
        }
        self._shown = True
        try:
            _extera.show_alert(json.dumps(payload, ensure_ascii=False))
        except BaseException:
            self.dismiss()
            raise
        return self

    def create(self):
        return self

    def dismiss(self):
        self._shown = False
        _builders.pop(self._id, None)

    def get_dialog(self):
        return self

    def __getattr__(self, item):
        if item.startswith("__"):
            raise AttributeError(item)
        return lambda *args, **kwargs: self


def dispatch(builder_id, which):
    builder = _builders.pop(builder_id, None)
    if builder is None:
        return
    builder._shown = False
    if which == -4:  # Closed without a selection.
        return
    if which >= 0:
        listener = builder._items_listener
    else:
        listener = builder._buttons.get(which, ("", None))[1]
    if listener is not None:
        builder._dispatch(listener, builder, which)


def unregister(plugin_id):
    for key, builder in list(_builders.items()):
        if builder._origin and builder._origin[0].id == plugin_id:
            builder.dismiss()


def __getattr__(name):
    # Any SDK name a plugin imports resolves to a harmless stand-in, so one
    # missing helper does not stop the whole plugin from loading.
    if name.startswith("__") and name.endswith("__"):
        raise AttributeError(name)
    return _compat.Stub(__name__ + "." + name)
