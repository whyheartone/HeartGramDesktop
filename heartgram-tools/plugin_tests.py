"""Offline desktop plugin regressions. Run python -B heartgram-tools/plugin_tests.py."""

import hashlib
import json
from pathlib import Path
import sys
# This directory contains a build helper named typing.py.
if sys.path and Path(sys.path[0]).resolve() == Path(__file__).resolve().parent:
    sys.path.pop(0)

from queue import Queue
import subprocess
import tempfile
import threading
import types
import unittest
from unittest.mock import patch

SDK = Path(__file__).resolve().parents[1] / "Telegram/SourceFiles/extera/python"
sys.path.insert(0, str(SDK))

# No Telegram session or network. Capture the exact native bridge arguments.
SENT = []
native = types.ModuleType("_extera")
native.log = lambda message: None
native.send_file = lambda *args: SENT.append(("file", *args))
native.send_message = lambda *args: SENT.append(("text", *args))
native.settings_changed = lambda plugin: None
sys.modules["_extera"] = native

import _compat
import client_utils as client
import extera_host as host

PLUGIN = """
__id__ = "hg_test"
__name__ = "Test"
from base_plugin import BasePlugin, HookResult, MenuItemData, MenuItemType
from ui.settings import Switch, Text, Slider, EditText
from client_utils import get_client, run_on_queue, send_text
from android_utils import run_on_ui_thread

class Test(BasePlugin):
    def on_plugin_load(self):
        self.add_on_send_message_hook()
        self.add_menu_item(MenuItemData(
            MenuItemType.MESSAGE_CONTEXT_MENU, "Test", item_id="test_menu",
            on_click=lambda ctx: self.post(int(ctx["dialog_id"]), "menu")))
        self.set_setting("loads", self.get_setting("loads", 0) + 1)

    def post(self, peer, label):
        def worker():
            run_on_ui_thread(lambda: send_text(peer, label))
        run_on_queue(worker)

    def on_send_message_hook(self, account, params):
        if params.message == ".queue":
            self.post(int(params.peer), str(account))
            return HookResult(strategy="CANCEL")
        if params.message == ".test":
            reply = params.replyToMsg
            get_client(account).send_text(params.peer, reply.messageText, reply)
            return HookResult(strategy="CANCEL")
        params.message += "!"
        return HookResult(strategy="MODIFY_FINAL", params=params)

    def create_settings(self):
        return [Switch("enabled", "Enabled", True),
                Text("Fonts", create_sub_fragment=self.fonts)]

    def fonts(self):
        return [Slider("size", "Size", 2, 0, 5, 0.5),
                EditText("family", "Font", max_length=25)]
"""


def call(method, **args):
    response = json.loads(host.dispatch(method, json.dumps(args)))
    if not response["ok"]:
        raise AssertionError(response["error"])
    return response["result"]


class HostTest(unittest.TestCase):
    def setUp(self):
        SENT.clear()
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.plugins = self.root / "plugins"
        self.plugins.mkdir()
        (self.plugins / "hg_test.plugin").write_text(PLUGIN, encoding="utf-8")
        self.addCleanup(self.shutdown)
        call("init", plugins=str(self.plugins), settings=str(self.root / "settings"),
             safe_mode=True)

    def shutdown(self):
        call("shutdown")
        host._records.clear()
        host._settings_cache.clear()
        sys.path.remove(str(self.plugins))

    def test_update_keeps_disabled_state_and_accepts_mobile_metadata(self):
        call("set_enabled", id="hg_test", enabled=False)
        call("set_safe_mode", enabled=False)
        path = self.root / "mobile.plugin"
        updated = PLUGIN.replace("__id__ =", "__id__: str =") + (
            '\n__version__ = "2"\n__desktop_os__ = "windows"\n')
        path.write_text(updated, encoding="utf-8-sig")
        self.assertEqual(call("metadata", path=str(path))["desktop_os"], "windows")
        row = call("install", path=str(path), sha256=call("metadata", path=str(path))["sha256"])
        self.assertFalse(row["enabled"] or row["loaded"])
        self.assertEqual(row["version"], "2")
        self.assertEqual(Path(row["path"]).read_bytes(), path.read_bytes())
        self.assertFalse(host._load_state()["hg_test"])
        self.assertTrue(call("set_enabled", id="hg_test", enabled=True)["loaded"])

    def test_invalid_filename_is_rejected_before_install(self):
        path = self.root / "broken.plugin"
        for key in ("../outside", "a/b", r"a\\b", "C:test", "nul", "com1.test", "_STATE", "", 7):
            with self.subTest(key=key):
                path.write_text(f"__id__ = {key!r}", encoding="utf-8")
                with self.assertRaises(ValueError):
                    host._install({"path": str(path),
                                   "sha256": hashlib.sha256(path.read_bytes()).hexdigest()})
        self.assertEqual([p.name for p in self.plugins.iterdir()], ["hg_test.plugin"])

    def test_failed_upgrade_leaves_active_plugin_running(self):
        call("set_safe_mode", enabled=False)
        path = self.root / "update.plugin"
        path.write_text(PLUGIN + '\n__version__ = "2"', encoding="utf-8")
        installed = self.plugins / "hg_test.plugin"
        before = installed.read_bytes()
        digest = call("metadata", path=str(path))["sha256"]
        with patch("os.replace", side_effect=PermissionError):
            with self.assertRaises(PermissionError):
                host._install({"path": str(path), "sha256": digest})
        self.assertTrue(call("list")[0]["loaded"])
        self.assertEqual(installed.read_bytes(), before)
        self.assertEqual(list(self.plugins.iterdir()), [installed])

    def test_settings_write_failure_preserves_disk_and_memory(self):
        host.set_setting("hg_test", "size", 3)
        file = self.root / "settings/hg_test.json"
        with self.assertRaises(TypeError):
            host.set_setting("hg_test", "size", object())
        with patch("os.replace", side_effect=PermissionError):
            with self.assertRaises(PermissionError):
                host.import_settings("hg_test", {"size": 6})
        self.assertEqual(host.export_settings("hg_test"), {"size": 3})
        self.assertEqual(json.loads(file.read_bytes()), {"size": 3})
        self.assertEqual(list(file.parent.iterdir()), [file])
        host._settings_cache.clear()
        file.write_text("[]", encoding="utf-8")
        self.assertEqual(host.get_setting("hg_test", "size", 7), 7)

    def test_failed_toggle_does_not_change_live_state(self):
        call("set_safe_mode", enabled=False)
        call("set_enabled", id="hg_test", enabled=True)
        with patch("os.replace", side_effect=PermissionError):
            with self.assertRaises(PermissionError):
                host._set_enabled({"id": "hg_test", "enabled": False})
        self.assertTrue(call("list")[0]["loaded"] and host._load_state()["hg_test"])

    def test_isolated_preview_matches_host_and_never_runs_the_plugin(self):
        path = self.root / "пример плагина.plugin"
        path.write_text('raise RuntimeError("Must not run during preview")\n' + PLUGIN,
                        encoding="utf-8-sig")
        command = [sys.executable, "-I", "-B", "-S", SDK / "plugin_analyzer.py",
                   "--preview", "ru", path]
        result = subprocess.run(command, capture_output=True, timeout=15, check=True)
        preview = json.loads(result.stdout)
        meta = call("metadata", path=str(path))
        self.assertEqual(preview["report"]["sha256"], meta.pop("sha256"))
        self.assertEqual(preview["meta"], meta)
        self.assertEqual(preview["report"], call("analyze", path=str(path), lang="ru"))
        path.write_text("invalid syntax !!!", encoding="utf-8")
        result = subprocess.run(command, capture_output=True, timeout=15)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(result.stdout)

    def test_locked_delete_leaves_plugin_active(self):
        call("set_safe_mode", enabled=False)
        with patch("os.remove", side_effect=PermissionError):
            with self.assertRaises(PermissionError):
                host._delete({"id": "hg_test"})
        self.assertTrue(call("list")[0]["loaded"])
        self.assertEqual(call("send_hook", text="test", peer=1)["text"], "test!")
        self.assertTrue(call("delete", id="hg_test"))
        self.assertFalse(call("list"))
        self.assertFalse((self.plugins / "hg_test.plugin").exists())
        self.assertEqual(host.get_setting("hg_test", "loads"), 1)

    def test_install_checks_preview_and_rejects_filename_collision(self):
        path = self.root / "update.plugin"
        path.write_text(PLUGIN, encoding="utf-8-sig")
        digest = call("metadata", path=str(path))["sha256"]
        self.assertEqual(call("analyze", path=str(path))["sha256"], digest)
        before = (self.plugins / "hg_test.plugin").read_bytes()
        path.write_text(PLUGIN + "\n# edited", encoding="utf-8")
        with self.assertRaises(ValueError):
            host._install({"path": str(path), "sha256": digest})
        self.assertEqual((self.plugins / "hg_test.plugin").read_bytes(), before)
        path.write_text(PLUGIN.replace("hg_test", "lib"), encoding="utf-8")
        lib = self.plugins / "lib.plugin"
        lib.write_bytes(b"value=42")
        digest = call("metadata", path=str(path))["sha256"]
        with self.assertRaises(ValueError):
            host._install({"path": str(path), "sha256": digest})
        self.assertEqual(lib.read_bytes(), b"value=42")

    def test_changed_plugin_is_rejected_before_parsing_on_the_ui_thread(self):
        path = self.root / "replacement.plugin"
        path.write_text(PLUGIN, encoding="utf-8")
        digest = call("metadata", path=str(path))["sha256"]
        path.write_bytes(b"not valid python !")
        with patch("plugin_analyzer.ast.parse", side_effect=AssertionError):
            for value in (digest, "", None):
                with self.assertRaisesRegex(ValueError, "changed"):
                    host._install({"path": str(path), "sha256": value})

    def test_corrupt_state_never_enables_plugins_on_restart(self):
        second = self.plugins / "extra.plugin"
        second.write_text(PLUGIN.replace("hg_test", "extra"), encoding="utf-8")
        state = Path(host._state_path())
        for data in ("{", "[]", '{"hg_test": "false"}'):
            with self.subTest(data=data):
                state.write_text(data, encoding="utf-8")
                host._records.clear()
                host.load_all()
                call("set_safe_mode", enabled=False)
                self.assertEqual(len(call("list")), 2)
                self.assertTrue(all(not p["enabled"] and not p["loaded"] for p in call("list")))
                self.assertEqual(state.read_text(encoding="utf-8"), data)
        call("set_enabled", id="hg_test", enabled=True)
        self.assertEqual(host._load_state(), {"hg_test": True, "extra": False})
        self.assertFalse(host.is_enabled("extra"))

    def test_in_place_install_and_disabled_reinstall(self):
        path = self.plugins / "extra.plugin"
        path.write_text(PLUGIN.replace("hg_test", "extra"), encoding="utf-8")
        digest = call("metadata", path=str(path))["sha256"]
        self.assertTrue(call("install", path=str(path), sha256=digest)["enabled"])
        call("set_enabled", id="extra", enabled=False)
        self.assertTrue(call("delete", id="extra"))
        path.write_text(PLUGIN.replace("hg_test", "extra"), encoding="utf-8")
        self.assertFalse(call("install", path=str(path), sha256=digest)["enabled"])
        with patch("builtins.open", side_effect=PermissionError):
            with self.assertRaises(PermissionError):
                host._set_enabled({"id": "extra", "enabled": True})
        self.assertFalse(host.is_enabled("extra"))

    def test_safe_mode_resume_and_unload(self):
        self.assertFalse(call("list")[0]["loaded"])
        self.assertIsNone(host.module_for("hg_test"))
        for loads in (1, 2):
            call("set_safe_mode", enabled=False)
            call("set_safe_mode", enabled=False)
            self.assertEqual(host.get_setting("hg_test", "loads"), loads)
            self.assertEqual(call("send_hook", text="test", peer=1),
                             {"strategy": "modify", "text": "test!"})
            call("set_safe_mode", enabled=True)
            self.assertNotIn("hg_test", sys.modules)
            self.assertNotIn("plugin_hg_test", sys.modules)
            self.assertEqual(call("send_hook", text="test", peer=1), {"strategy": "default"})
        call("set_enabled", id="hg_test", enabled=False)
        call("set_safe_mode", enabled=False)
        self.assertFalse(call("list")[0]["loaded"])

    def test_safe_and_disabled_imports(self):
        import importlib
        for paused in (True, False):
            with self.subTest(safe_mode=paused):
                if not paused:
                    call("set_enabled", id="hg_test", enabled=False)
                    call("set_safe_mode", enabled=False)
                with self.assertRaises(ModuleNotFoundError):
                    importlib.import_module("hg_test")
                self.assertIsNone(host.module_for("hg_test"))
                self.assertFalse(call("list")[0]["loaded"])
        call("set_enabled", id="hg_test", enabled=True)
        self.assertIs(importlib.import_module("hg_test"), host.module_for("hg_test"))
        self.assertEqual(host.get_setting("hg_test", "loads"), 1)

    def test_disabled_plugin_cannot_run_under_filename_alias(self):
        import importlib
        self.shutdown()
        self.addCleanup(sys.modules.pop, "renamed", None)
        (self.plugins / "hg_test.plugin").rename(self.plugins / "renamed.plugin")
        call("init", plugins=str(self.plugins), settings=str(self.root / "settings"),
             safe_mode=True)
        call("set_enabled", id="hg_test", enabled=False)
        call("set_safe_mode", enabled=False)
        with self.assertRaises(ModuleNotFoundError):
            importlib.import_module("renamed")

    def test_startup_indexes_dependencies_before_running_plugins(self):
        self.shutdown()
        settings = self.root / "settings"
        (settings / "_state.json").write_text('{"hg_test": false}', encoding="utf-8")
        for name in ("hg_shared", "hg_plain", "hg_utils", "hg_test"):
            self.addCleanup(sys.modules.pop, name, None)
        (self.plugins / "hg_plain.py").write_text("value = 1", encoding="utf-8")
        (self.plugins / "hg_utils.plugin").write_text("value = 2", encoding="utf-8")
        shared = PLUGIN.replace("hg_test", "hg_shared").replace("test_menu", "shared_menu")
        (self.plugins / "hg_shared.plugin").write_text(shared, encoding="utf-8")
        (self.plugins / "aaa.plugin").write_text("""
__id__ = "hg_consumer"
from base_plugin import BasePlugin
import hg_plain, hg_utils, hg_shared
try:
    import hg_test
except ModuleNotFoundError:
    pass
else:
    raise RuntimeError("disabled dependency ran at startup")
class Consumer(BasePlugin):
    def on_plugin_load(self):
        self.set_setting("total", hg_plain.value + hg_utils.value)
""", encoding="utf-8")
        with patch.object(host, "_load_state", wraps=host._load_state) as read_state:
            call("init", plugins=str(self.plugins), settings=str(settings), safe_mode=False)
            plugins = {item["id"]: item for item in call("list")}
            self.assertTrue(plugins["hg_consumer"]["loaded"], plugins["hg_consumer"]["error"])
            self.assertEqual(host.get_setting("hg_consumer", "total"), 3)
            self.assertTrue(plugins["hg_shared"]["loaded"])
            self.assertIs(sys.modules["hg_shared"], host.module_for("hg_shared"))
            self.assertNotIn("hg_test", sys.modules)
            self.assertEqual(read_state.call_count, 1)

    def test_command_reply_topic_and_account(self):
        call("set_safe_mode", enabled=False)
        result = call("send_hook", peer=-123, account=3, topic=40, text=".test", reply_to=42,
                      reply_context={"peer": -123, "message_id": 42, "message_text": "hello"})
        self.assertEqual(result, {"strategy": "cancel"})
        self.assertEqual(SENT, [("text", -123, "hello", "[]", 42, 3, 40)])

    def capture_ui(self):
        queue = Queue()
        native.run_on_main = lambda fn, delay: queue.put(fn)
        self.addCleanup(delattr, native, "run_on_main")
        call("set_safe_mode", enabled=False)
        return queue

    def test_queue_keeps_account_and_topic_after_cast_to_int(self):
        ui = self.capture_ui()
        for account, topic in [(0, 4), (2, 45)]:
            result = call("send_hook", peer=-123, account=account, topic=topic, text=".queue")
            self.assertEqual(result, {"strategy": "cancel"})
        callbacks = [ui.get(timeout=3), ui.get(timeout=3)]
        for callback in reversed(callbacks):
            callback()
        self.assertCountEqual(SENT, [
            ("text", -123, "0", "[]", 0, 0, 4),
            ("text", -123, "2", "[]", 0, 2, 45),
        ])
        client.send_text(-123, "outside")
        self.assertEqual(SENT[-1][-2:], (-1, 0))

    def test_menu_reply_and_queued_work_after_reload(self):
        ui = self.capture_ui()
        context = {"peer": -123, "account": 2, "message_id": 45, "topic": 12}
        self.assertTrue(call("menu_click", id="test_menu", context=context))
        ui.get(timeout=3)()
        self.assertEqual(SENT, [("text", -123, "menu", "[]", 0, 2, 12)])
        self.assertTrue(call("menu_click", id="test_menu", context=context))
        callback = ui.get(timeout=3)
        call("set_safe_mode", enabled=True)
        call("set_safe_mode", enabled=False)
        callback()
        self.assertEqual(len(SENT), 1)

    def test_nested_settings_do_not_replace_parent(self):
        call("set_safe_mode", enabled=False)
        items = call("settings", id="hg_test")
        self.assertTrue(items[1]["submenu"])
        child = call("settings", id="hg_test", page=[1])
        self.assertEqual(child[0]["step"], 0.5)
        self.assertEqual(child[1]["max_length"], 25)
        call("setting_changed", id="hg_test", page=[1], index=0, value=2.5)
        call("setting_changed", id="hg_test", page=[], index=0, value=False)
        self.assertEqual(call("settings", id="hg_test", page=[1])[0]["value"], 2.5)
        self.assertFalse(call("settings", id="hg_test")[0]["value"])
        call("set_safe_mode", enabled=True)
        self.assertFalse(call("setting_changed", id="hg_test", page=[1], index=0, value=5))

    def test_media_kinds_and_android_accessors(self):
        for kind in ("photo", "gif", "video", "sticker_static", "sticker_video",
                     "sticker_animated", "document"):
            with self.subTest(kind=kind):
                obj = _compat.MessageObject(12, 4, {"type": kind, "file_name": "demo.webp"})
                self.assertEqual(obj.isPhoto(), kind == "photo")
                self.assertEqual(obj.isSticker(), kind.startswith("sticker"))
                self.assertEqual(obj.isGif(), kind == "gif")
                self.assertEqual(obj.isVideo(), kind == "video")
                self.assertEqual(obj.isAnimatedSticker(), kind == "sticker_animated")
                self.assertEqual(obj.isVideoSticker(), kind == "sticker_video")
                self.assertIs(obj.getDocument(), _compat.MessageObject.getDocument(obj.messageOwner))
                self.assertIs(obj.getPhoto(), _compat.MessageObject.getPhoto(obj.messageOwner))

    def test_photo_and_document_captions(self):
        photo = self.root / "тест.jpg"
        photo.write_bytes(b"fixture")
        peer = _compat.DialogId(-44, 2, 19)
        reply = _compat.MessageObject(peer, 81)
        client.send_photo(peer=peer, file_path=photo, caption="<b>🌍</b>",
                          parse_mode="html", replyToMsg=reply, high_quality=True)
        self.assertEqual(SENT[0][:6], ("file", -44, str(photo), 81, True, "🌍"))
        self.assertEqual(json.loads(SENT[0][6]), [["bold", 0, 2, ""]])
        self.assertEqual(SENT[0][-2:], (2, 19))
        client.send_message({"peer": peer, "path": str(photo), "caption": "**test**",
                             "replyToMsg": {"id": 13}}, parse_mode="markdown")
        self.assertEqual(SENT[1][:6], ("file", -44, str(photo), 13, False, "test"))
        client.get_client(2).send_document(peer, str(photo), "doc", None, reply)
        self.assertEqual(SENT[2][:6], ("file", -44, str(photo), 81, True, "doc"))
        client.send_document(-44, photo, "doc", None, reply, 2, 63)
        self.assertEqual(SENT[3][-2:], (2, 63))
        with self.assertRaises(ValueError):
            client.get_client(3).send_photo(peer, str(photo))
        with self.assertRaises(TypeError):
            client.send_photo(peer, str(photo), peer=55)
        self.assertEqual(len(SENT), 4)

    def test_legacy_and_mobile_text_signatures(self):
        peer = _compat.TLRPC.TL_peerChannel(channel_id=88)
        client.send_text(peer, "**ok**", "markdown", 23)
        client.send_text(peer=peer, text="**ok**", replyToMsg=23, parse_mode="markdown")
        self.assertEqual(SENT[0], SENT[1])
        self.assertEqual(SENT[0][1:3], (-88, "ok"))
        self.assertEqual(SENT[0][4], 23)

    def test_gif_does_not_replace_neighboring_file(self):
        try:
            import av
            from PIL import Image
        except ImportError:
            self.skipTest("requires the portable media packages")
        source = self.root / "example.gif"
        neighbor = source.with_suffix(".mp4")
        neighbor.write_bytes(b"untouched")
        scratch = self.root / "uploads"
        scratch.mkdir()
        native.upload_dir = str(scratch)
        frames = [Image.new("RGB", (81, 65), name) for name in ("red", "blue", "green")]
        frames[0].save(source, save_all=True, append_images=frames[1:], duration=100)
        for _ in range(2):
            client.send_document(100, source)
        self.assertEqual(neighbor.read_bytes(), b"untouched")
        self.assertNotEqual(SENT[0][2], SENT[1][2])
        for _, _, path, *_ in SENT:
            self.assertEqual(Path(path).parent, scratch)
            with av.open(path) as output:
                self.assertEqual(sum(1 for _ in output.decode(video=0)), 3)

    def test_queue_and_nonblocking_media_lookup(self):
        ready = threading.Event()
        client.run_on_queue(ready.set, queue=client.GLOBAL_QUEUE, delay_ms=1)
        self.assertTrue(ready.wait(2))
        info = {"type": "photo", "path": str(self.root / "pending.jpg")}
        params = _compat.SendMessageParams(1, ".test", 4, info)
        self.assertEqual(client.get_reply_media(params), info)


if __name__ == "__main__":
    unittest.main()
