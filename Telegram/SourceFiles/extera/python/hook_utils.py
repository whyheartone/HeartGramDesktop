"""Reflection for the mobile API objects represented in HeartGram Desktop."""
from _compat import Stub
from desktop_hooks import JavaClass, SITES, class_name


def find_class(name):
    name = str(name)
    if class_name(name) in SITES or class_name(name) in ("UserConfig", "TLRPC"):
        return JavaClass(name)
    if name.startswith("org.telegram.tgnet.TLRPC$"):
        return JavaClass(name)
    return None


def java_class(clazz):
    if isinstance(clazz, JavaClass):
        return clazz
    return JavaClass(clazz if isinstance(clazz, str) else class_name(clazz))


_as_class = java_class


def get_method(clazz, method_name, *param_types):
    cls = java_class(clazz)
    if method_name not in SITES.get(cls.short, ()):
        return None
    return cls.getDeclaredMethod(method_name, *param_types)


def get_constructor(clazz, *param_types):
    return get_method(clazz, "<init>", *param_types)


def get_private_field(obj, name):
    if not name or name.startswith("__"):
        return None
    if isinstance(obj, Stub):
        return vars(obj).get(name)
    return obj.get(name) if isinstance(obj, dict) else getattr(obj, name, None)


def set_private_field(obj, name, value):
    if not name or name.startswith("__") or isinstance(obj, (Stub, type, JavaClass)):
        return False
    try:
        if isinstance(obj, dict):
            obj[name] = value
        else:
            setattr(obj, name, value)
        return True
    except (AttributeError, TypeError):
        return False


def get_static_private_field(clazz, name):
    from _compat import jclass
    if isinstance(clazz, (str, JavaClass)):
        clazz = jclass(clazz if isinstance(clazz, str) else clazz.name)
    return get_private_field(clazz, name) if isinstance(clazz, type) else None


set_static_private_field = set_private_field


def __getattr__(name):
    if name.startswith("__"):
        raise AttributeError(name)
    return Stub(__name__ + "." + name)
