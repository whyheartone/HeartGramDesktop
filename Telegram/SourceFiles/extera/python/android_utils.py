import _compat
from itertools import count
from typing import Any, Callable

import _extera


def log(data: Any):
    _extera.log(str(data))


def safe_call(fn, *args, **kwargs):
    if fn is None:
        return None
    try:
        return fn(*args, **kwargs)
    except BaseException as error:
        log(f"UI callback failed: {error}")
        return None


def get_context():
    return _compat._ApplicationLoader.applicationContext


def get_activity():
    return _compat._LaunchActivity.instance


# Keep the plugin callable on the Python side. Native timers retain only
# a small token once the task has been cancelled or its plugin unloaded.
_jobs = {}
_sequence = count()


def _run(token):
    entry = _jobs.pop(token, None)
    if entry:
        safe_call(entry[2])


def _cancel_tasks(plugin_id):
    for token, (owner, _, _) in list(_jobs.items()):
        if owner == plugin_id:
            _jobs.pop(token, None)


def cancel_run_on_ui_thread(fn):
    key = _compat.callback_key(fn)
    for token, (_, registered, _) in list(_jobs.items()):
        if registered == key:
            _jobs.pop(token, None)


def run_on_ui_thread(fn: Callable, delay: int = 0):
    origin = _compat._invocation.get()
    token = next(_sequence)
    _jobs[token] = (origin[0].id if origin else None,
                    _compat.callback_key(fn), _compat.bind_callback(fn))
    try:
        _extera.run_on_main(lambda: _run(token), max(0, int(delay or 0)))
    except BaseException:
        _jobs.pop(token, None)
        raise


def copy_to_clipboard(text: str) -> bool:
    _extera.copy(str(text))
    return True


class OnClickListener:
    def __init__(self, fn: Callable):
        self.fn = _compat.bind_callback(fn) if fn else None

    def onClick(self, view=None):
        safe_call(self.fn, view)


class OnLongClickListener:
    def __init__(self, fn: Callable):
        self.fn = _compat.bind_callback(fn) if fn else None

    def onLongClick(self, view=None):
        return bool(safe_call(self.fn, view))


class _Runnable:
    def __init__(self, fn):
        self.run = _compat.bind_callback(fn)


class R:
    def __call__(self, fn):
        return _Runnable(fn)

    def __getattr__(self, item):
        return 0


R = R()


def __getattr__(name):
    # Any SDK name a plugin imports resolves to a harmless stand-in, so one
    # missing helper does not stop the whole plugin from loading.
    if name.startswith("__") and name.endswith("__"):
        raise AttributeError(name)
    return _compat.Stub(__name__ + "." + name)
