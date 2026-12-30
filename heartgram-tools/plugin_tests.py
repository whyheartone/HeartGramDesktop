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

    def test_mobile_peer_id_video_audio_and_ttl(self):
        peer = _compat.DialogId(-44, 2, 73)
        client.send_message({"peer_id": peer, "message": "hey"})
        self.assertEqual(SENT[-1][1:], (-44, "hey", "[]", 0, 2, 73))
        client.send_message({"peer_id": 7, "peer": 8, "message": "ok"})
        self.assertEqual(SENT[-1][1], 8)
        path = self.root / "video.mp4"
        path.write_bytes(b"fixture")
        client.send_video(peer, str(path), "<i>ok</i>", "HTML", 16, 2)
        self.assertEqual(SENT[-1][:6], ("file", -44, str(path), 16, False, "ok"))
        self.assertEqual(json.loads(SENT[-1][6]), [["italic", 0, 2, ""]])
        client.get_client(2).send_video(peer, path, hasMediaSpoilers=True)
        self.assertFalse(SENT[-1][4])
        self.assertEqual(SENT[-1][7:], (2, 73, False, True, 0))
        for helper in (client.send_audio, client.send_document):
            helper(peer, path)
            self.assertTrue(SENT[-1][4])
        for helper in (client.send_photo, client.send_video, client.send_document,
                       client.send_audio, client.send_text):
            with self.assertRaises(ValueError):
                helper(peer, str(path), ttl=5)
        self.assertEqual(len(SENT), 6)

    def test_stale_menu_destinations_and_drawer_context(self):
        from base_plugin import MenuItemData
        plugin, = self.hook_fixture()
        seen = []
        plugin.add_menu_item(MenuItemData("message_context_menu", "Send", item_id="save_peer",
                                          on_click=seen.append))
        ctx = dict(account=8, self_id=33, peer=-10, topic=4, message_id=45)
        for action in ("replace", "reload"):
            self.assertTrue(call("menu_click", id="save_peer", context=ctx))
            selected = seen.pop()
            peers = [selected["peer"], selected["fragment"].getDialogId(),
                     selected["message"].getDialogId()]
            client.send_text(peers[0], "allowed")
            self.assertEqual(SENT[-1][5:7], (8, 4))
            if action == "replace":
                call("active_account", account=8, self_id=44)
                ctx["self_id"] = 44
            else:
                call("set_enabled", id=plugin.id, enabled=False)
                call("set_enabled", id=plugin.id, enabled=True)
            for peer in peers:
                with self.assertRaises(RuntimeError):
                    client.send_text(peer, "stale")
        self.assertEqual(len(SENT), 2)
        with patch.object(native, "current_peer", return_value=99, create=True):
            dialog = _compat.DialogId(0, 8)
            self.assertEqual(_compat.call_plugin(host._records[plugin.id], dialog,
                                                 client.get_current_dialog_id), 0)

    def test_gif_conversion_rechecks_destination_before_upload(self):
        from base_plugin import MenuItemData
        plugin, = self.hook_fixture()
        seen = []
        plugin.add_menu_item(MenuItemData("profile_action_menu", "Job", item_id="job",
                                          on_click=lambda ctx: seen.append(ctx["peer"])))
        self.assertTrue(call("menu_click", id="job", context=dict(account=2, self_id=23, peer=55)))
        source = self.root / "original.gif"
        source.write_bytes(b"fixture")
        target = self.root / "hg_gif_temp.mp4"
        target.write_bytes(b"converted")
        def convert(path):
            call("set_enabled", id=plugin.id, enabled=False)
            return str(target)
        with patch.object(native, "upload_dir", self.root.as_posix(), create=True), \
                patch.object(_compat, "_gif_to_mp4", side_effect=convert):
            with self.assertRaises(RuntimeError):
                client.send_document(seen[0], source)
        self.assertFalse(target.exists())
        self.assertEqual(source.read_bytes(), b"fixture")
        self.assertFalse(SENT)

    def test_unloaded_settings_writes_do_not_affect_reloaded_plugin(self):
        plugin, = self.hook_fixture()
        plugin.on_plugin_unload = lambda: plugin.set_setting("final", True)
        call("set_enabled", id=plugin.id, enabled=False)
        call("set_enabled", id=plugin.id, enabled=True)
        current = host._records[plugin.id].instance
        self.assertTrue(current.get_setting("final"))
        current.set_setting("value", 7)
        plugin.set_setting("value", 8)
        self.assertEqual(current.get_setting("value"), 7)
        plugin.import_settings({"value": 9})
        self.assertEqual(current.get_setting("value"), 7)

    def test_settings_window_and_generation_isolation(self):
        from ui.settings import Text, Switch
        plugin, = self.hook_fixture()
        clicks = []
        def page(key):
            return [Text(key, on_click=lambda view: clicks.append(key),
                         create_sub_fragment=lambda: [Text(key + "!")]), Switch(key, key)]
        def show(window, key):
            plugin.create_settings = lambda: page(key)
            rows = call("settings", id=plugin.id, window=window)
            return dict(id=plugin.id, window=window, token=rows[0]["token"])
        a = show("one", "a")
        b = show("two", "b")
        self.assertTrue(call("setting_click", **a, index=0))
        self.assertEqual(clicks, ["a"])
        self.assertEqual(call("settings", id=plugin.id, window="one", page=[0])[0]["text"], "a!")
        c = show("one", "c")
        self.assertEqual(call("settings", id=plugin.id, window="one",
                              parent_token=a["token"], page=[0]), [])
        self.assertFalse(call("setting_click", **a, index=0))
        self.assertFalse(call("setting_changed", **a, index=1, value=True))
        self.assertIsNone(plugin.get_setting("c"))
        self.assertTrue(call("setting_click", **b, index=0))
        self.assertTrue(call("setting_click", **c, index=0))
        self.assertEqual(clicks, ["a", "b", "c"])
        call("settings_closed", id=plugin.id, window="one", page=[])
        self.assertFalse(call("setting_click", **c, index=0))
        self.assertTrue(call("setting_click", **b, index=0))

    def test_conditions_keep_quoted_operators_and_signed_peer_ids(self):
        from base_plugin import HookFilter, MenuItemData, MenuItemType
        import desktop_hooks as hooks
        plugin, = self.hook_fixture()
        plugin.add_menu_item(MenuItemData(
            MenuItemType.CHAT_ACTION_MENU, "Signed", item_id="signed",
            condition="peer == -41 && !user && chat != null"))
        def visible(peer):
            return [x["id"] for x in call("menu_list", type="chat_action_menu",
                                          context=dict(peer=peer, account=3, peer_name="Test"))]
        self.assertIn("signed", visible(-41))
        self.assertNotIn("signed", visible(-40))
        seen = []
        plugin.hook_method(("SendMessagesHelper", "sendMessage"),
            before=lambda p: seen.append(p.args[0].message),
            filters=HookFilter.condition(
                r'''args[0].message == "!test && \"yes!\" || ok" || args[0].message == 'don\'t!' '''))
        for text in ('!test && "yes!" || ok', "don't!", "other"):
            call("send_hook", text=text, peer=-41)
        self.assertEqual(seen, ['!test && "yes!" || ok', "don't!"])
        for expression in ("-true", "-peer", "-(1 + 1)", "peer.__class__", "open('test')"):
            self.assertFalse(hooks.matches(expression, dict(peer=41)))

    def test_failing_after_restores_arguments_and_shared_result(self):
        first, second = self.hook_fixture("second_test")
        trail = []
        def check(param):
            trail.append((param.args[0].message, param.getResult() is param.args[0],
                          param.hasThrowable(), param.returnEarly))
            param.args[0].message += "!"
        def fail(param):
            param.args[0].message = "partial"
            param.args.clear()
            param.setThrowable(ValueError("failed"))
            raise RuntimeError("handler failed")
        method = ("SendMessagesHelper", "sendMessage")
        first.hook_method(method, after=check, priority=80)
        second.hook_method(method, after=fail, priority=20)
        self.assertEqual(call("send_hook", text="ok", peer=7),
                         dict(strategy="modify", text="ok!"))
        self.assertEqual(trail, [("ok", True, False, False)])

    def test_result_filters_only_match_after_method(self):
        from base_plugin import HookFilter
        plugin, = self.hook_fixture()
        seen = []
        plugin.hook_method(("SendMessagesHelper", "sendMessage"),
            before=lambda p: seen.append("before"),
            after=lambda p: seen.append("after"),
            before_filters=HookFilter.Or(HookFilter.RESULT_IS_NULL, HookFilter.result_not_equal(5)),
            after_filters=HookFilter.Or(HookFilter.RESULT_NOT_NULL))
        call("send_hook", text="test", peer=7)
        self.assertEqual(seen, ["after"])

    def test_android_clipboard_plain_text_write(self):
        from android.content import ClipData, ClipboardManager, Context
        from org.telegram.messenger import ApplicationLoader

        context = ApplicationLoader.applicationContext
        clipboard = context.getSystemService(Context.CLIPBOARD_SERVICE)
        self.assertIsInstance(clipboard, ClipboardManager)
        self.assertFalse(hasattr(clipboard, "getPrimaryClip"))
        with patch.object(native, "copy", create=True) as copied:
            text = "9007199254740995 🐱"
            clipboard.setPrimaryClip(ClipData.newPlainText("Document ID", text))
            with self.assertRaises(TypeError):
                clipboard.setPrimaryClip(object())
            copied.assert_called_once_with(text)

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


    def hook_fixture(self, *extra_ids):
        for plugin_id in extra_ids:
            path = self.root / (plugin_id + ".plugin")
            path.write_text(PLUGIN.replace("hg_test", plugin_id), "utf-8")
            call("install", path=str(path), sha256=call("metadata", path=str(path))["sha256"])
        call("set_safe_mode", enabled=False)
        plugins = [host._records[name].instance for name in ("hg_test", *extra_ids)]
        for plugin in plugins:
            plugin.remove_on_send_message_hook()
        return plugins

    def test_mobile_chain_priorities_overlapping_patterns_and_cancel(self):
        from base_plugin import HookStrategy, HookResult
        first, second, third = self.hook_fixture("second_test", "third_test")
        trail = []
        def change(name, account, request):
            trail.append((name, account, request.message, request.peer.channel_id))
            request.message += "a"
            request.silent = True
            return HookResult(HookStrategy.MODIFY, request=request)
        def final(name, account, request):
            request.message += "b"
            request.no_webpage = True
            return HookResult("MODIFY_FINAL", request=request)
        first.add_hook("messages_sendMessage", priority=70)
        first.add_hook("sendMessage", True, 100)
        second.add_hook("TL_messages_sendMessage", priority=90)
        third.add_hook("TL_messages_sendMessage", priority=0)
        first.pre_request_hook = change
        second.pre_request_hook = final
        third.pre_request_hook = lambda *args: HookResult("CANCEL")
        self.assertEqual(call("send_hook", text="x", account=3, peer=-24),
                         dict(strategy="modify", text="xab", no_webpage=True, silent=True))
        self.assertEqual(trail, [("TL_messages_sendMessage", 3, "x", 24)])
        second.remove_hook("TL_messages_sendMessage")
        self.assertEqual(call("send_hook", text="x", peer=-24)["strategy"], "cancel")
        self.assertEqual(len(trail), 2)
        first.remove_hook("sendMessage")
        first.remove_hook("messages_sendMessage")
        self.assertEqual(call("send_hook", text="y", peer=10)["strategy"], "cancel")
        self.assertEqual(len(trail), 2)

    def test_failed_hooks_and_default_do_not_leak_changes(self):
        from base_plugin import HookResult
        first, second, third = self.hook_fixture("second_test", "third_test")
        for plugin, priority in zip((first, second, third), (3, 2, 1)):
            plugin.add_hook("send_message_hook", priority=priority)
        def broken(account, params):
            params.message = "broken"
            raise ValueError("isolated")
        def observe(account, params):
            params.message = "ignored"
            return HookResult()
        first.on_send_message_hook = broken
        second.on_send_message_hook = observe
        third.on_send_message_hook = lambda account, params: (
            HookResult("CANCEL") if params.message == ".private" else HookResult())
        self.assertEqual(call("send_hook", peer=101, text=".private"), {"strategy": "cancel"})
        self.assertEqual(call("send_hook", peer=101, text="plain"), {"strategy": "default"})

    def test_mobile_formatted_response_and_preserve_unmodified_tags(self):
        from base_plugin import HookResult, HookStrategy
        from org.telegram.tgnet import TLRPC as TL
        plugin, = self.hook_fixture()
        plugin.add_on_send_message_hook()
        def rewrite(account, params):
            if params.message != ".wiki":
                return None
            params.message = "🙂 wiki"
            params.entities.add(TL.TL_messageEntityBlockquote(offset=0, length=7, collapsed=True))
            params.entities.add(TL.TL_messageEntityTextUrl(offset=3, length=4, url="https://example.org"))
            return HookResult(HookStrategy.MODIFY, params=params)
        plugin.on_send_message_hook = rewrite
        self.assertEqual(call("send_hook", account=2, peer=-52, text=".wiki"), dict(
            strategy="modify", text="🙂 wiki", entities=[
                ["blockquote_collapsed", 0, 7, ""], ["url", 3, 4, "https://example.org"]]))
        self.assertEqual(call("send_hook", text="🙂", peer=12,
                              entities=[["custom_emoji", 0, 2, "9007199254740993"]]),
                         {"strategy": "default"})

    def test_reflection_before_after_filters_unhook_and_replace(self):
        from base_plugin import MethodHook, HookFilter, hook_filters, MethodReplacement
        from hook_utils import find_class, get_method
        from org.telegram.messenger import SendMessagesHelper
        plugin, = self.hook_fixture()
        order = []
        class Observe(MethodHook):
            @hook_filters(HookFilter.Condition('args[0].message == "x"'))
            def before_hooked_method(self, param):
                order.append(("in", param.thisObject.currentAccount))
                param.args.get(0).message += "!"
            @hook_filters([HookFilter.RESULT_NOT_NULL])
            def after_hooked_method(self, param):
                order.append(("out", param.getResult().message))
        method = get_method(find_class("org.telegram.messenger.SendMessagesHelper"), "sendMessage")
        token = plugin.hook_method(method, Observe(), priority=80)
        other = plugin.hook_all_methods(SendMessagesHelper.class_, "sendMessage",
            before=lambda p: order.append("in"), after=lambda p: order.append("out"), priority=50)
        self.assertEqual(call("send_hook", text="x", account=5, peer=123)["text"], "x!")
        self.assertEqual(order, [("in", 5), "in", "out", ("out", "x!")])
        other.unhook()
        self.assertEqual(call("send_hook", text="y", peer=123), {"strategy": "default"})
        self.assertEqual(order[-1], ("out", "y"))
        self.assertTrue(token.unhook())
        self.assertFalse(token.unhook())
        plugin.hook_method((SendMessagesHelper, "sendMessage"), MethodReplacement())
        self.assertEqual(call("send_hook", text="x", peer=123), {"strategy": "cancel"})
        self.assertIsNone(plugin.hook_method(("UnknownAndroidView", "onDraw"), before=lambda p: None))
        self.assertIn("UnknownAndroidView.onDraw", call("list")[0]["unsupported_hooks"])
        call("set_enabled", id="hg_test", enabled=False)
        self.assertEqual(call("send_hook", text="x", peer=123), {"strategy": "default"})

    def test_typing_post_and_active_subscriptions(self):
        import desktop_hooks as hooks
        from base_plugin import HookResult
        masks, results = [], []
        with patch.object(native, "set_hook_mask", masks.append, create=True):
            plugin, = self.hook_fixture()
            plugin.add_hook("TL_messages_setTyping")
            self.assertEqual(masks[-1], hooks.MENUS | hooks.TYPING)
            plugin.pre_request_hook = lambda n, a, r: HookResult("CANCEL") if r.top_msg_id == 12 else None
            self.assertTrue(call("typing_hook", peer=-7, account=3, topic=12))
            self.assertFalse(call("typing_hook", peer=-7, account=3, topic=5))
            plugin.post_request_hook = lambda n, a, r, e: results.append((n, a, e.text if e else type(r).__name__))
            for error in ("", "TIMEOUT"):
                call("request_post", peer=-7, account=3, name="TL_messages_setTyping", error=error)
            self.assertEqual(results, [("TL_messages_setTyping", 3, "TL_boolTrue"),
                                       ("TL_messages_setTyping", 3, "TIMEOUT")])
            plugin.add_hook("TL_updateNewMessage")
            self.assertTrue(masks[-1] & hooks.INCOMING)
            call("set_safe_mode", enabled=True)
            self.assertEqual(masks[-1], 0)
            self.assertFalse(call("typing_hook", peer=-7, topic=12))

    def test_petpet_menu_switches_and_stale_click(self):
        from base_plugin import MenuItemData, MenuItemType
        from ui.settings import Switch
        other, pet = self.hook_fixture("petpet")
        seen = []
        context = dict(account=8, peer=13, self_id=33)
        menus = {"message": MenuItemType.MESSAGE_CONTEXT_MENU,
                 "profile": MenuItemType.PROFILE_ACTION_MENU,
                 "chat": MenuItemType.CHAT_ACTION_MENU}
        def visible(where):
            return [item["id"] for item in call("menu_list", type=str(menus[where]), context=context)]
        for where, kind in menus.items():
            pet.add_menu_item(MenuItemData(kind, "Petpet", item_id="petpet_" + where,
                                           on_click=lambda ctx: seen.append(ctx["peer"])))
        other.set_setting("enable_profile_menu", False)  # unrelated plugin owns this key
        other.add_menu_item(MenuItemData(menus["profile"], "Other", item_id="other_profile"))
        pet.create_settings = lambda: [Switch("enable_" + k + "_menu", k, True) for k in menus]
        self.assertEqual([x["value"] for x in call("settings", id="petpet")], [True, False, False])
        self.assertEqual(visible("profile"), ["other_profile"])
        self.assertEqual(visible("chat"), [])
        self.assertIn("petpet_message", visible("message"))
        self.assertTrue(call("menu_click", id="petpet_message", context=context))
        pet.set_setting("enable_message_menu", False)
        self.assertNotIn("petpet_message", visible("message"))
        self.assertFalse(call("menu_click", id="petpet_message", context=context))
        self.assertEqual(seen, [13])
        for where in ("profile", "chat"):
            pet.set_setting("enable_" + where + "_menu", True)
            self.assertIn("petpet_" + where, visible(where))
        host._settings_cache.pop("petpet")
        self.assertIn("petpet_chat", visible("chat"))
        self.assertNotIn("petpet_message", visible("message"))

    def test_menu_conditions_aliases_stale_tokens_and_accounts(self):
        from base_plugin import MenuItemData
        first, second = self.hook_fixture("second_test")
        seen = []
        def register(plugin):
            return plugin.add_menu_item(MenuItemData("profile_action_menu", "Profile",
                item_id="same", condition="user != null || chat != null",
                on_click=lambda ctx: seen.append((ctx["fragment"].getDialogId(),
                    ctx["chat"].title, plugin.client.account, ctx["account"]))))
        self.assertNotEqual(register(first), register(second))
        first.add_menu_item(MenuItemData("profile_action_menu", "Hidden", condition="user != null"))
        first.add_menu_item(MenuItemData("profile_action_menu", "Unreadable", condition="danger()"))
        info = dict(account=8, peer=-13, peer_name="Club", self_id=33)
        items = call("menu_list", type="profile_action_menu", context=info)
        self.assertEqual([x["text"] for x in items], ["Profile", "Profile"])
        action = dict(id=items[0]["id"], token=items[0]["token"], context=info)
        self.assertTrue(call("menu_click", **action))
        self.assertEqual(seen, [(-13, "Club", 8, 8)])
        register(first)
        self.assertFalse(call("menu_click", **action))
        self.assertEqual(client.get_user_config(8).getClientUserId(), 33)
        self.assertIsNone(client.get_messages_controller(7).getChat(13))

    def test_mobile_updates_observers_edits_and_deletes(self):
        from base_plugin import HookResult
        from org.telegram.messenger import NotificationCenter, MessageObject
        plugin, = self.hook_fixture()
        plugin.add_hook("TL_update", True)
        seen = []
        plugin.on_updates_hook = lambda n, a, u: seen.append((n, a, u.updates.size()))
        def update(name, account, event):
            seen.append((name, account))
            if event.message and event.message.message == "ignore":
                return HookResult("CANCEL")
        plugin.on_update_hook = update
        class Listener:
            def didReceivedNotification(self, event, account, args):
                if event == NotificationCenter.messagesDeleted:
                    seen.append(("delete", account, list(args[0]), args[1]))
                else:
                    msg = args[1].get(0)
                    seen.append((event, args[0], msg.getSenderId(), msg.messageText,
                                 msg.getTopicId(), MessageObject.getTopicId(account, msg.messageOwner)))
        center = client.get_notification_center(3)
        listener = Listener()
        record = host._records[plugin.id]
        for event in (center.didReceiveNewMessages, center.replaceMessagesObjects, center.messagesDeleted):
            _compat.call_plugin(record, None, center.addObserver, listener, event)
        data = dict(account=3, peer=-10, sender_id=64, message_id=73, topic=6, peer_kind="channel")
        for name, body in (("TL_updateNewChannelMessage", "hi"), ("TL_updateEditChannelMessage", "edit"),
                           ("TL_updateNewChannelMessage", "ignore")):
            call("update_event", name=name, message_text=body, **data)
        call("update_event", name="TL_updateDeleteChannelMessages", ids=[73], **data)
        self.assertIn(("TL_updates", 3, 1), seen)
        self.assertIn((center.didReceiveNewMessages, -10, 64, "hi", 6, 6), seen)
        self.assertIn((center.replaceMessagesObjects, -10, 64, "edit", 6, 6), seen)
        self.assertFalse(any("ignore" in row for row in seen))
        self.assertEqual(seen[-1], ("delete", 3, [73], 10))
        n = len(seen)
        call("set_enabled", id="hg_test", enabled=False)
        call("update_event", name="TL_updateNewChannelMessage", message_text="later", **data)
        self.assertEqual(len(seen), n)

    def test_screen_lifecycle_and_worker_cleanup(self):
        from base_plugin import AppEvent
        plugin, = self.hook_fixture()
        events = []
        plugin.on_app_event = events.append
        plugin.register_cleanup(lambda: events.append("removed"))
        plugin.hook_all_methods("org.telegram.ui.ChatActivity", "onFragmentCreate",
            after=lambda p: events.append((p.thisObject.getDialogId(), p.thisObject.getCurrentUser().username)))
        call("app_event", event="PAUSE")
        call("app_event", event="RESUME")
        call("screen_event", peer=23, peer_username="person", event="onFragmentCreate",
             account=0, screen="ChatActivity")
        call("set_safe_mode", enabled=True)
        self.assertEqual(events, [AppEvent.PAUSE, AppEvent.RESUME, (23, "person"), AppEvent.STOP, "removed"])

    def test_resolve_username_callback_petpet_and_late_completion(self):
        from java.util.concurrent import CountDownLatch, TimeUnit
        from org.telegram.messenger import ImageLocation, FileLoader
        from org.telegram.tgnet import TLRPC as TL
        plugin, = self.hook_fixture()
        record = host._records[plugin.id]
        peer = _compat.DialogId(-77, 42, 87)
        pending, timers, replies = [], [], []
        plugin.add_hook("TL_contacts_resolveUsername")
        plugin.post_request_hook = lambda name, account, obj, error: replies.append(("post", account))
        def ready(reply, error):
            user = client.get_messages_controller().getUserOrChat("@TestOne")
            replies.append((reply.users.get(0).id, user.id, _compat.current_account(), error))
        request = TL.TL_contacts_resolveUsername(username="@testone")
        latch = CountDownLatch(1)
        self.assertFalse(getattr(latch, "await")(5, TimeUnit.SECONDS))
        latch.countDown()
        self.assertTrue(getattr(latch, "await")(1, TimeUnit.MILLISECONDS))
        with patch.object(native, "send_request", lambda x: pending.append(json.loads(x)), create=True), \
                patch.object(native, "run_on_main", lambda fn, ms: timers.append(fn), create=True):
            token = _compat.call_plugin(record, peer, client.send_request, request, client.RequestCallback(ready))
            self.assertEqual(pending[-1], dict(name="TL_contacts_resolveUsername", account=42,
                                              username="testone", token=str(token)))
            self.assertTrue(call("request_pending", token=token))
            data = dict(token=token, account=42, peer=123, peer_kind="user", peer_username="testone")
            self.assertTrue(call("request_callback", **data))
            timers[0]()
            self.assertEqual(replies, [("post", 42), (123, 123, 42, None)])
            self.assertIsNone(client.get_messages_controller(3).getUserOrChat("testone"))
            user = client.get_messages_controller(42).getUserOrChat("testone")
            location = _compat.call_plugin(record, peer, ImageLocation.getForUserOrChat, 42, user, 1)
            self.assertEqual(pending[-1]["peer"], 123)
            call("request_callback", token=pending[-1]["token"], account=42, path="avatar.jpg")
            self.assertEqual(FileLoader.getPathToAttach(location.photoSize).getPath(), "avatar.jpg")
            token = _compat.call_plugin(record, peer, client.send_request, request, ready)
            call("set_safe_mode", enabled=True)
            call("set_safe_mode", enabled=False)
            self.assertFalse(call("request_pending", token=token))
            self.assertFalse(call("request_callback", token=token, account=42, peer=123))
            self.assertEqual(len(replies), 2)

    def test_request_boundaries_cancel_timeout_invalid_and_unknown(self):
        from org.telegram.tgnet import TLRPC as TL
        from base_plugin import HookResult
        plugin, = self.hook_fixture()
        record = host._records[plugin.id]
        peer = _compat.DialogId(20, 1)
        errors, timers, pending = [], [], []
        def request(req):
            return _compat.call_plugin(record, peer, client.send_request, req,
                                       lambda r, e: errors.append(e.text))
        plugin.add_hook("TL_contacts_resolveUsername")
        with patch.object(native, "send_request", lambda x: pending.append(json.loads(x)), create=True), \
                patch.object(native, "run_on_main", lambda fn, ms: timers.append(fn), create=True):
            self.assertFalse(request(TL.TL_other()))
            self.assertFalse(request(TL.TL_contacts_resolveUsername(username="a/b")))
            plugin.pre_request_hook = lambda *a: HookResult("CANCEL")
            self.assertFalse(request(TL.TL_contacts_resolveUsername(username="example")))
            self.assertFalse(pending)
            req = TL.TL_messages_getStickerSet(stickerset=TL.TL_inputStickerSetID(id=234, access_hash=-777))
            token = request(req)
            self.assertEqual(pending[-1]["access_hash"], "-777")
            timers[-1]()
            self.assertFalse(call("request_callback", token=token, account=1))
            self.assertEqual(errors, ["DESKTOP_REQUEST_UNSUPPORTED", "DESKTOP_REQUEST_INVALID",
                                      "DESKTOP_REQUEST_CANCELLED", "DESKTOP_TIMEOUT"])
            token = request(req)
            _compat.call_plugin(record, peer, client.get_connections_manager(1).cancelRequest, token)
            self.assertFalse(call("request_pending", token=token))
            self.assertFalse(call("request_callback", token=token))



    def test_incoming_worker_bounded_does_not_block_cancel_and_discards_backlog(self):
        import desktop_events as events
        plugin, = self.hook_fixture()
        plugin.add_hook("TL_updateNewMessage")
        entered, resume, stopped = (threading.Event() for i in range(3))
        received = []
        def message(name, account, event):
            received.append(event.message.id)
            entered.set()
            resume.wait(4)
            stopped.set()
        plugin.on_update_hook = message
        data = dict(account=1, peer=123, name="TL_updateNewMessage", message_text="test")
        self.addCleanup(resume.set)
        self.assertTrue(call("queue_update", message_id=1, **data))
        self.assertTrue(entered.wait(2))
        for i in range(2, 258):
            self.assertTrue(call("queue_update", message_id=i, **data))
        self.assertFalse(call("queue_update", message_id=258, **data))
        call("drop_updates")
        with events._backlog_lock:
            self.assertEqual(len(events._backlog), 0)
        self.assertFalse(stopped.is_set())
        resume.set()
        self.assertTrue(stopped.wait(1))
        self.assertEqual(received, [1])

    def test_alert_dismiss_reopen_and_failed_show(self):
        from ui import alert
        plugin, = self.hook_fixture()
        record = host._records[plugin.id]
        dialog = _compat.DialogId(-74, 3, 10)
        clicks, ids = [], []
        builder = alert.AlertDialogBuilder().set_positive_button("ok", lambda: clicks.append(1))
        def show():
            _compat.call_plugin(record, dialog, builder.show)
        with patch.object(native, "show_alert", lambda data: ids.append(json.loads(data)["id"]), create=True):
            for _ in range(50):
                show()
                show()
                call("alert_click", id=ids[-1], which=-4)
                self.assertNotIn(ids[-1], alert._builders)
            self.assertEqual(len(ids), 50)
            show()
            call("alert_click", id=ids[-2], which=-1)
            self.assertEqual(clicks, [])
            call("alert_click", id=ids[-1], which=-1)
            call("alert_click", id=ids[-1], which=-1)
            self.assertEqual(clicks, [1])
        with patch.object(native, "show_alert", side_effect=RuntimeError("closed"), create=True):
            with self.assertRaises(RuntimeError):
                show()
            self.assertFalse(builder._shown)
            self.assertNotIn(builder._id, alert._builders)

    def test_alert_bound_to_account_and_unloaded_plugin(self):
        from ui.alert import AlertDialogBuilder
        plugin, = self.hook_fixture()
        record = host._records[plugin.id]
        dialog = _compat.DialogId(-74, 3, 10)
        alerts, clicks = [], []
        with patch.object(native, "show_alert", lambda data: alerts.append(json.loads(data)), create=True):
            for _ in range(2):
                builder = AlertDialogBuilder()
                builder.set_positive_button("ok", lambda: clicks.append(_compat.current_account()))
                _compat.call_plugin(record, dialog, builder.show)
            call("alert_click", id=alerts[0]["id"], which=-1)
            call("set_enabled", id="hg_test", enabled=False)
            call("set_enabled", id="hg_test", enabled=True)
            call("alert_click", id=alerts[1]["id"], which=-1)
            self.assertEqual(clicks, [3])

    def test_successful_sticker_pack_and_document_identifiers(self):
        from java import jclass
        plugin, = self.hook_fixture()
        record = host._records[plugin.id]
        reply = _compat.MessageObject.from_context(dict(
            account=5, peer=-80, message_id=48, reply_media=dict(type="sticker_static",
            id="9007199254740993", set_id="9007199254740995", set_hash="-55")))
        document = reply.getDocument()
        self.assertEqual(document.id, 9007199254740993)
        query = jclass("org.telegram.tgnet.TLRPC$TL_messages_getStickerSet")()
        query.stickerset = document.attributes[0].stickerset
        calls, pending = [], []
        with patch.object(native, "send_request", lambda data: pending.append(json.loads(data)), create=True), \
                patch.object(native, "run_on_main", lambda fn, ms: None, create=True):
            token = _compat.call_plugin(record, _compat.DialogId(-80, 5), client.send_request,
                                        query, lambda r, e: calls.append((r, e)))
            self.assertEqual(pending[-1]["set_id"], "9007199254740995")
            call("request_callback", token=token, account=5, set_id="9007199254740995",
                 access_hash="-55", short_name="Demo", title="Example",
                 count=1, documents=["9007199254740993"])
        response, error = calls[0]
        self.assertIsNone(error)
        self.assertEqual(response.set.short_name, "Demo")
        self.assertEqual(response.documents.get(0).id, document.id)


    def test_selected_account_nested_scope_and_slot_reuse(self):
        from hook_utils import get_static_private_field
        from org.telegram.messenger import UserConfig
        plugin, = self.hook_fixture()
        record = host._records[plugin.id]
        call("active_account", account=0, self_id=99, self_name="Test Owner")
        self.assertEqual(UserConfig.selectedAccount, 0)
        self.assertEqual(get_static_private_field("org.telegram.messenger.UserConfig",
                                                "selectedAccount"), 0)
        self.assertEqual(client.get_user_config().getCurrentUser().first_name, "Test")
        peer = _compat.DialogId(-77, 0, 4)
        collected = []
        def check():
            collected.append((client.get_hook_account(), client.get_selected_account(),
                              client.get_account_instance().getUserConfig().getClientUserId()))
        bound = _compat.call_plugin(record, peer, _compat.bind_callback, check)
        call("active_account", account=1, self_id=101)
        with client.hook_scope(1):
            bound()
            with client.account_scope(0):
                check()
            self.assertEqual(client.get_hook_account(), 1)
        self.assertIsNone(client.get_hook_account())
        self.assertEqual(collected, [(0, 1, 99), (0, 1, 99)])
        call("active_account", account=0, self_id=154)
        bound()
        self.assertEqual(len(collected), 2)
        self.assertIsNone(client.get_messages_controller().getUser(99))
        call("active_account")
        self.assertEqual(client.get_selected_account(), -1)
        self.assertIsNone(_compat.current_account())

    def test_named_queues_run_serially_and_discard_disabled_owner(self):
        from android_utils import R
        plugin, = self.hook_fixture()
        record = host._records[plugin.id]
        peer = _compat.DialogId(123, 8)
        trace = []
        gate, entered, finished = threading.Event(), threading.Event(), threading.Event()
        queue = client.get_queue_by_name(client.STAGE_QUEUE)
        def first():
            entered.set()
            gate.wait(3)
            trace.append(("first", client.get_hook_account()))
        _compat.call_plugin(record, peer, queue.postRunnable, first)
        try:
            self.assertTrue(entered.wait(2))
            late = R(lambda: trace.append("late"))
            queue.postRunnable(late, 60000)
            queue.cancelRunnable(late)
            client.get_client(3).run_on_queue(
                lambda: trace.append(("second", client.get_hook_account())), queue=client.STAGE_QUEUE)
            queue.postRunnable(R(lambda: trace.append("third")))
            queue.postRunnable(finished.set)
            self.assertFalse(finished.is_set())
            _compat.call_plugin(record, peer, queue.postRunnable, lambda: trace.append("old"), 60000)
            call("set_enabled", id="hg_test", enabled=False)
        finally:
            gate.set()
        self.assertTrue(finished.wait(2))
        self.assertEqual(trace, [("first", 8), ("second", 3), "third"])
        with queue._wake:
            self.assertFalse(queue._pending)

    def test_method_errors_restore_arguments_and_filter_plain_functions(self):
        from java.lang import Class
        from base_plugin import HookFilter, hook_filters, PluginsConstants, MenuItemType
        from hook_utils import get_private_field, set_private_field
        from org.telegram.messenger import SendMessagesHelper
        plugin, = self.hook_fixture()
        method = Class.forName("org.telegram.messenger.SendMessagesHelper").getDeclaredMethod("sendMessage")
        observations = []
        def broken(param):
            param.args[0].message = "invalid"
            param.setResult(None)
            raise SystemExit(1)
        @hook_filters(HookFilter.argument_is_instance_of(index=0,
                      cls=SendMessagesHelper.SendMessageParams),
                      HookFilter.condition('args[0].message == "test"'))
        def before(param):
            obj = param.args[0]
            param.setObjectExtra("prior", get_private_field(obj, "message"))
            set_private_field(obj, "message", "ok")
        def after(param):
            observations.append((param.getObjectExtra("prior"), param.getResultOrThrowable().message))
        plugin.hook_method(method, broken, priority=100)
        plugin.hook_method(method, before, after=after)
        self.assertEqual(call("send_hook", text="test", peer=10), {"strategy": "modify", "text": "ok"})
        self.assertEqual(call("send_hook", text="other", peer=10), {"strategy": "default"})
        self.assertEqual(observations, [("test", "ok"), (None, "other")])
        self.assertEqual(PluginsConstants.MenuItemTypes.MAIN_MENU, MenuItemType.MAIN_MENU)
        with patch.object(host, "log") as log:
            plugin.logger.info("status %d", 3)
            log.assert_called_once_with("[hg_test] [INFO] status 3")

    def test_system_exit_in_plugin_load_does_not_stop_host(self):
        path = self.root / "bad_exit.plugin"
        path.write_text(PLUGIN.replace("hg_test", "bad_exit") + "\nraise SystemExit(2)\n", "utf-8")
        call("install", path=str(path), sha256=call("metadata", path=str(path))["sha256"])
        call("set_safe_mode", enabled=False)
        self.assertIn("SystemExit", host._records["bad_exit"].error)
        self.assertTrue(host._records["hg_test"].instance)
        self.assertIsNone(host._records["bad_exit"].instance)


    def test_mobile_media_and_forwarded_message_metadata(self):
        from org.telegram.tgnet import TLRPC as TL
        from org.telegram.messenger import MessageObject
        message = MessageObject.from_context(dict(
            peer=-10, sender_id=55, account=3, message_id=12, message_text="Caption", edit_date=134,
            silent=True, pinned=True, forward={"date": 122, "peer": -56},
            reply_media=dict(type="audio", id="144115188075855875", duration_ms=20300,
                             title="Title", performer="Artist", size=74565, file_name="test.mp3")))
        owner = message.messageOwner
        self.assertTrue(message.isForwarded() and owner.silent and owner.pinned)
        self.assertEqual((owner.fwd_from.from_id.channel_id, owner.edit_date), (56, 134))
        self.assertTrue(message.isMusic() and not message.isVoice())
        self.assertEqual((message.getSize(), message.getDuration(), message.caption), (74565, 20, "Caption"))
        self.assertEqual(message.getDocument().id, 144115188075855875)
        self.assertIsInstance(owner.media, TL.MessageMedia)
        attr = message.getDocument().attributes.get(0)
        self.assertIsInstance(attr, TL.DocumentAttribute)
        self.assertEqual((attr.title, attr.performer, attr.voice), ("Title", "Artist", False))
        for kind, method in (("round_video", "isRoundVideo"), ("voice", "isVoice")):
            msg = MessageObject.from_context(dict(peer=1, reply_media=dict(type=kind), forward={"date": 123}))
            self.assertTrue(getattr(msg, method)())
            self.assertIsNone(msg.messageOwner.fwd_from.from_id)
            self.assertFalse(msg.getDocument()._path)

    def test_ui_runnables_cancel_and_unload(self):
        from android_utils import R, safe_call, run_on_ui_thread, get_activity, get_context
        from org.telegram.messenger import AndroidUtilities
        plugin, = self.hook_fixture()
        ui = self.capture_ui()
        record = host._records[plugin.id]
        peer = _compat.DialogId(-77, 7, 99)
        callbacks = []
        def schedule():
            action = R(lambda: callbacks.append("cancelled"))
            AndroidUtilities.runOnUIThread(action, 2500)
            AndroidUtilities.cancelRunOnUIThread(action)
            AndroidUtilities.runOnUIThread(R(lambda: callbacks.append(client.get_hook_account())))
            run_on_ui_thread(lambda: callbacks.append("stale"), 3000)
        _compat.call_plugin(record, peer, schedule)
        ui.get(timeout=2)()
        ui.get(timeout=2)()
        call("set_enabled", id="hg_test", enabled=False)
        call("set_enabled", id="hg_test", enabled=True)
        ui.get(timeout=2)()
        self.assertEqual(callbacks, [7])
        self.assertIsNone(safe_call(None))
        self.assertIsNone(safe_call(lambda: 0 / 0))
        self.assertIsNotNone(get_activity())
        self.assertIsNotNone(get_context())

    def test_analyzer_reports_mobile_message_events_without_execution(self):
        path = self.root / "mobile_notifications.plugin"
        for code in ("def on_update_hook(self, *args): pass",
                     "self.add_hook('TL_updateEditChannelMessage')",
                     "center.addObserver(self, NotificationCenter.didReceiveNewMessages)"):
            path.write_text("__id__='event_test'\nraise SystemExit(2)\n" + code + "\n", "utf-8")
            report = call("analyze", path=str(path))
            self.assertIn("messages_read", {f["id"] for f in report["findings"]})


    def test_mobile_setting_arguments_right_click_and_reload(self):
        from ui.settings import Text, Selector, EditText, Slider
        plugin, = self.hook_fixture()
        clicks = []
        def make():
            return [Text("Open", "Description", "msg_link", True, False,
                         lambda view: clicks.append("normal"), lambda: clicks.append("secondary")),
                    Selector("theme", "Style", 0, ["A", "B"], "Description", "msg_theme", clicks.append),
                    EditText("note", "Note", "", True, 80, None, clicks.append),
                    Slider("fraction", "Value", 0.1, 0, 1, 0.25, on_change=clicks.append),
                    Selector("old", "Old", 0, ["Old"], "msg_info", clicks.append),
                    EditText("old_note", "Old", "", False, 8, clicks.append)]
        plugin.create_settings = make
        rows = call("settings", id=plugin.id)
        token = rows[0]["token"]
        self.assertEqual(rows[1]["subtext"], "Description")
        self.assertTrue(rows[0]["clickable"] and rows[0]["long_clickable"])
        self.assertEqual(rows[3]["value"], 0)
        self.assertEqual(rows[4]["icon"], "msg_info")
        for long_click in (False, True):
            self.assertTrue(call("setting_click", id=plugin.id, index=0, token=token,
                                 long_click=long_click))
        for index, value in enumerate((1, "word", 0.64, 0, "test"), 1):
            self.assertTrue(call("setting_changed", id=plugin.id, index=index,
                                 token=token, value=value))
        self.assertEqual(clicks, ["normal", "secondary", 1, "word", 0.75, 0, "test"])
        self.assertEqual(Slider("s", "Level", 2, 0, 10, 2).normalize(float("nan")), 2)
        call("set_enabled", id="hg_test", enabled=False)
        call("set_enabled", id="hg_test", enabled=True)
        self.assertNotEqual(call("settings", id="hg_test")[0]["token"], token)
        self.assertFalse(call("setting_changed", id="hg_test", token=token, index=0, value=True))
        self.assertFalse(call("setting_click", id="hg_test", token=token, index=0))


    def test_mobile_reply_from_plain_thread_cannot_cross_account_or_reload(self):
        from base_plugin import HookResult, HookStrategy
        from org.telegram.tgnet import TLRPC as TL
        from java.util import ArrayList
        plugin, = self.hook_fixture()
        captured = []
        def intercept(account, params):
            captured.append(params)
            return HookResult(HookStrategy.CANCEL)
        plugin.on_send_message_hook = intercept
        plugin.add_on_send_message_hook()
        call("active_account", account=0, self_id=120)
        self.assertEqual(call("send_hook", text=".test", account=0, peer=-10, topic=11),
                         {"strategy": "cancel"})
        params = captured[0]
        params.message = "Heading\nExcerpt"
        params.entities = ArrayList()
        params.entities.add(TL.TL_messageEntityBlockquote(offset=8, length=7, collapsed=True))
        results = Queue()
        def complete():
            try:
                client.get_send_messages_helper().sendMessage(params)
                results.put("ok")
            except (ValueError, RuntimeError) as error:
                results.put(type(error).__name__)
        def finish():
            worker = threading.Thread(target=complete)
            worker.start()
            worker.join(2)
            return results.get(timeout=2)
        self.assertEqual(finish(), "ok")
        self.assertEqual(SENT[0][5:], (0, 11, False, False, 0, 120))
        self.assertEqual(json.loads(SENT[0][3])[0][0], "blockquote_collapsed")
        call("active_account", account=2, self_id=333)
        self.assertEqual(finish(), "ValueError")
        call("active_account", account=0, self_id=120)
        call("set_enabled", id="hg_test", enabled=False)
        call("set_enabled", id="hg_test", enabled=True)
        self.assertEqual(finish(), "RuntimeError")
        self.assertEqual(len(SENT), 1)

    def test_selected_keyboard_legacy_and_current_views(self):
        from base_plugin import MenuItemData
        from java import jclass
        from org.telegram.tgnet import TLRPC as TL
        from org.telegram.tgnet.tl import TL_keyboard as KB
        plugin, = self.hook_fixture()
        received, constructed = [], []
        plugin.hook_method(("MessageObject", "<init>"), lambda p: constructed.append(p.args[1]))
        plugin.add_menu_item(MenuItemData("message_context_menu", "Inspect",
            on_click=lambda ctx: received.append(ctx["message"])))
        data = dict(account=8, peer=-80, message_id=15, via_bot_id=343, reply_markup=dict(
            rows=[[dict(type="Callback", text="Run", data="YQD/", icon="9007199254740997", bg_primary=True),
                   dict(type="Url", text="Browse", url="https://example.test/")],
                  [dict(type="SwitchInline", text="Search", same_peer=True, query="q"),
                   dict(type="Callback", requires_password=True, data="YQD/")]]))
        items = call("menu_list", type="message_context_menu", context=data)
        self.assertFalse(constructed)
        item = next(i for i in items if i["text"] == "Inspect")
        self.assertTrue(call("menu_click", id=item["id"], token=item["token"], context=data))
        self.assertEqual(len(constructed), 1)
        self.assertIsNone(constructed[0].reply_markup)
        msg, = received
        self.assertTrue(msg.hasInlineBotButtons())
        self.assertEqual(msg.messageOwner.via_bot_id, 343)
        markup = msg.messageOwner.reply_markup
        self.assertIsInstance(markup, TL.ReplyMarkup)
        self.assertIsInstance(markup, TL.TL_replyInlineMarkup)
        self.assertIsInstance(markup.rows.get(0), KB.KeyboardInlineButtonRow)
        callback, link = markup.rows.get(0).buttons
        self.assertIsInstance(callback, TL.TL_keyboardButtonCallback)
        self.assertIsInstance(callback, KB.TL_keyboardInlineButton)
        self.assertIsInstance(callback.type, KB.TL_inlineButtonTypeCallback)
        self.assertIsInstance(callback.type, jclass("org.telegram.tgnet.tl.TL_keyboard$InlineButtonType"))
        self.assertEqual(callback.data, b"a\0\xff")
        self.assertEqual(callback.data, callback.type.data)
        self.assertEqual(callback.style.icon, 9007199254740997)
        self.assertTrue(callback.style.bg_primary)
        self.assertEqual(link.type.url, "https://example.test/")
        switch, protected = markup.rows.get(1).buttons
        self.assertTrue(switch.type.same_peer)
        self.assertEqual(switch.query, "q")
        self.assertTrue(protected.requires_password)
        self.assertIsNone(protected.data)
        data["reply_markup"] = dict(resize=True, single_use=True, placeholder="Phone",
                                   rows=[[dict(type="RequestPhone", text="Number")]])
        data["reply_markup"]["inline"] = False
        self.assertTrue(call("menu_click", id=item["id"], token=item["token"], context=data))
        self.assertFalse(received[-1].hasInlineBotButtons())
        keyboard = received[-1].messageOwner.reply_markup
        self.assertIsInstance(keyboard, TL.TL_replyKeyboardMarkup)
        self.assertTrue(keyboard.single_use and keyboard.resize)
        self.assertEqual(keyboard.placeholder, "Phone")
        self.assertIsInstance(keyboard.rows[0].buttons[0].type, KB.TL_buttonTypeRequestPhone)

    def test_deferred_hook_is_not_a_nested_hook(self):
        from android_utils import run_on_ui_thread
        plugin, = self.hook_fixture()
        tasks, seen = [], []
        def before(param):
            seen.append(param.thisObject.getId())
            if len(seen) == 1:
                run_on_ui_thread(param.thisObject.getId)
        plugin.hook_method(("MessageObject", "getId"), before)
        message = _compat.MessageObject.from_context(dict(account=2, peer=-1, message_id=42))
        with patch.object(native, "run_on_main", lambda fn, delay: tasks.append(fn), create=True):
            self.assertEqual(message.getId(), 42)
            self.assertEqual(seen, [42])
            tasks.pop()()
            self.assertEqual(seen, [42, 42])

    def test_mobile_stop_event_and_cleanup_even_on_failure(self):
        plugin, = self.hook_fixture()
        event = plugin.stop_event
        self.assertIs(event, plugin.stop_event)
        self.assertFalse(event.is_set())
        trace = []
        def unload():
            trace.append(("unload", event.is_set()))
            raise ValueError("unload failed")
        plugin.on_plugin_unload = unload
        plugin.register_cleanup(lambda: trace.append(("cleanup", event.is_set())))
        call("set_enabled", id=plugin.id, enabled=False)
        self.assertEqual(trace, [("unload", False), ("cleanup", True)])
        self.assertTrue(event.is_set())
        call("set_enabled", id=plugin.id, enabled=True)
        other = host._records[plugin.id].instance
        self.assertFalse(other.stop_event.is_set())
        call("set_safe_mode", enabled=True)
        self.assertTrue(other.stop_event.is_set())

    def test_account_client_cached_at_load_and_captured_from_hook(self):
        plugin, = self.hook_fixture()
        call("active_account", account=0, self_id=33)
        cached = plugin.client
        pinned = plugin.client(0)
        self.assertEqual(cached.account, 0)
        with client.hook_scope(7):
            captured = plugin.client
            self.assertEqual(cached.get_account_instance().getUserConfig().currentAccount, 7)
            self.assertEqual(pinned.account, 0)
            self.assertEqual(cached.get_messages_controller().currentAccount, 7)
        call("active_account", account=1, self_id=44)
        self.assertEqual(cached.account, 1)
        self.assertEqual(captured.account, 7)
        self.assertEqual(pinned.account, 0)
        call("active_account")

    def test_mobile_send_options_and_invalid_schedules(self):
        photo = self.root / "sample.png"
        photo.write_bytes(b"fixture")
        peer = _compat.DialogId(-44, 2, 73)
        client.send_text(peer, "https://example.test", searchLinks=False)
        self.assertEqual(SENT[-1][5:], (2, 73, False, True, 0))
        when = 2000000000
        client.send_message(dict(peer=peer, message="test", notify=False, scheduleDate=when))
        self.assertEqual(SENT[-1][5:], (2, 73, True, False, when))
        client.send_message(dict(peer=peer, path=str(photo), notify=False, hasMediaSpoilers=True,
                                 scheduleDate=when, sendingHighQuality=True))
        self.assertEqual(SENT[-1][4:], (True, "", "[]", 2, 73, True, True, when))
        client.get_client(2).send_photo(peer, str(photo), hasMediaSpoilers=True)
        self.assertEqual(SENT[-1][7:], (2, 73, False, True, 0))
        for value in (True, -3, 0x80000000, "invalid"):
            with self.assertRaises(ValueError):
                client.send_message(dict(peer=peer, message="test", scheduleDate=value))
        with self.assertRaises(ValueError):
            client.send_message(dict(peer=peer, message="test", ttl=5))
        self.assertEqual(len(SENT), 4)

    def test_bad_method_handler_cannot_swallow_the_next_command(self):
        from base_plugin import HookResult
        offender, normal = self.hook_fixture("next_command")
        site = ("SendMessagesHelper", "sendMessage")
        def broken_before(p):
            if p.args[0].message == ".private":
                p.args.clear()
        def broken_after(p):
            if p.getResult() is not None:
                p.getResult().message = "leaked partial edit"
                raise RuntimeError("interrupted")
        offender.hook_method(site, before=broken_before, after=broken_after)
        normal.add_on_send_message_hook()
        normal.on_send_message_hook = lambda a, p: (
            HookResult("CANCEL") if p.message == ".private" else None)
        self.assertEqual(call("send_hook", text=".private", peer=7), {"strategy": "cancel"})
        self.assertEqual(call("send_hook", text="ordinary", peer=7), {"strategy": "default"})
        def invalid(a, params):
            params.message = ["wrong type"]
            return HookResult("MODIFY", params=params)
        offender.on_send_message_hook = invalid
        offender.add_on_send_message_hook(priority=300)
        self.assertEqual(call("send_hook", text=".private", peer=7), {"strategy": "cancel"})

    def test_mobile_scalar_return_early_consumes_without_sending(self):
        from base_plugin import MethodReplacement
        plugin, = self.hook_fixture()
        send = ("SendMessagesHelper", "sendMessage")
        request = ("ConnectionsManager", "sendRequest")
        for value in (0, False, 7, None):
            with self.subTest(value=value):
                def consume(p):
                    p.setResult(value)
                token = plugin.hook_method(send, before=consume)
                self.assertEqual(call("send_hook", text=".private", peer=7), {"strategy": "cancel"})
                token.unhook()
                token = plugin.hook_method(request, before=consume)
                self.assertTrue(call("typing_hook", peer=7, account=3))
                self.assertEqual(call("send_hook", text=".private", peer=7), {"strategy": "cancel"})
                token.unhook()
        class Stop(MethodReplacement):
            def replace_hooked_method(self, p):
                return False
        plugin.hook_method(send, Stop())
        self.assertEqual(call("send_hook", text=".private", peer=7), {"strategy": "cancel"})

    def test_android_after_request_id_cannot_undo_command_cancellation(self):
        from base_plugin import HookResult
        plugin, = self.hook_fixture()
        plugin.add_on_send_message_hook()
        def rewrite(account, params):
            if params.message == ".private":
                return HookResult("CANCEL")
            params.message += "!"
            return HookResult("MODIFY", params=params)
        plugin.on_send_message_hook = rewrite
        plugin.hook_method(("SendMessagesHelper", "sendMessage"), after=lambda p: p.setResult(False))
        plugin.hook_method(("ConnectionsManager", "sendRequest"), after=lambda p: p.setResult(42))
        self.assertEqual(call("send_hook", text=".private", peer=7), {"strategy": "cancel"})
        self.assertEqual(call("send_hook", text="test", peer=7), {"strategy": "modify", "text": "test!"})
        self.assertFalse(call("typing_hook", peer=7))

    def test_invalid_constructor_and_entity_edits_are_rolled_back(self):
        from base_plugin import HookResult
        bad, normal = self.hook_fixture("next_command")
        site = ("SendMessagesHelper$SendMessageParams", "<init>")
        def invalid_constructor(p):
            p.thisObject.message = "not valid"
            p.args.append("extra")
        bad.hook_method(site, before=invalid_constructor)
        normal.add_on_send_message_hook()
        def command(account, params):
            if params.message == ".private":
                return HookResult("CANCEL")
        normal.on_send_message_hook = command
        bad.add_hook("TL_messages_sendMessage")
        for invalid in (_compat.TLRPC.TL_messageEntityBold(offset="abc", length=1),
                        ["url", 1, 2, object()], ["url", 0, 1, "\ud800"]):
            def broken(name, account, request):
                request.message = "discard this edit"
                request.entities.add(invalid)
                return HookResult("MODIFY", request=request)
            bad.pre_request_hook = broken
            self.assertEqual(call("send_hook", text=".private", peer=7), {"strategy": "cancel"})
            self.assertEqual(call("send_hook", text="test", peer=7), {"strategy": "default"})
        def broken_text(name, account, request):
            request.message = "\udfff"
            return HookResult("MODIFY", request=request)
        bad.pre_request_hook = broken_text
        self.assertEqual(call("send_hook", text="test", peer=7), {"strategy": "default"})

    def test_mobile_observers_are_unique_per_bound_method_and_plugin(self):
        first, second = self.hook_fixture("second_test")
        one, two = (host._records[p.id] for p in (first, second))
        center = client.get_notification_center(3)
        seen = []
        class Listener:
            def receive(self, event, account, args):
                seen.append((_compat._invocation.get()[0].id, account, event))
        listener = Listener()
        event = center.didReceiveNewMessages
        for record in (one, one, two):
            _compat.call_plugin(record, None, center.addObserver, listener.receive, event)
        center.postNotificationName(event, 7, [])
        self.assertEqual(seen, [(first.id, 3, event), (second.id, 3, event)])
        seen.clear()
        _compat.call_plugin(one, None, center.removeObserver, listener.receive, event)
        center.postNotificationName(event, 8, [])
        self.assertEqual(seen, [(second.id, 3, event)])
        _compat.call_plugin(two, None, center.removeObserver, listener.receive, event)
        center.postNotificationName(event, 9, [])
        self.assertEqual(len(seen), 1)

    def test_cancel_bound_methods_on_background_and_ui_queues(self):
        import android_utils as ui
        first, second = self.hook_fixture("second_test")
        one, two = (host._records[p.id] for p in (first, second))
        tasks = self.capture_ui()
        queue = client.get_queue_by_name(client.EXTERNAL_NETWORK_QUEUE)
        seen = []
        class Listener:
            def invoke(self):
                seen.append(_compat._invocation.get()[0].id)
        listener = Listener()
        for record in (one, two):
            _compat.call_plugin(record, None, ui.run_on_ui_thread, listener.invoke, 500)
            _compat.call_plugin(record, None, queue.postRunnable, listener.invoke, 60000)
        _compat.call_plugin(one, None, ui.cancel_run_on_ui_thread, listener.invoke)
        _compat.call_plugin(one, None, queue.cancelRunnable, listener.invoke)
        for _ in range(2):
            tasks.get(timeout=2)()
        self.assertEqual(seen, [second.id])
        self.assertEqual(len(queue._pending), 1)
        _compat.call_plugin(two, None, queue.cancelRunnable, listener.invoke)
        self.assertFalse(queue._pending)
        _compat.call_plugin(one, None, ui.run_on_ui_thread, seen.clear, 500)
        _compat.call_plugin(one, None, ui.cancel_run_on_ui_thread, seen.clear)
        tasks.get(timeout=2)()
        self.assertEqual(seen, [second.id])


if __name__ == "__main__":
    unittest.main()
