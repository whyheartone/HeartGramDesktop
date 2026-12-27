"""Offline desktop plugin regressions. Run python -B heartgram-tools/plugin_tests.py."""

import json
from pathlib import Path
import sys
# This directory contains a build helper named typing.py.
if sys.path and Path(sys.path[0]).resolve() == Path(__file__).resolve().parent:
    sys.path.pop(0)

import tempfile
import threading
import types
import unittest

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
from base_plugin import BasePlugin, HookResult
from ui.settings import Switch, Text, Slider, EditText
from client_utils import get_client

class Test(BasePlugin):
    def on_plugin_load(self):
        self.add_on_send_message_hook()
        self.set_setting("loads", self.get_setting("loads", 0) + 1)

    def on_send_message_hook(self, account, params):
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

    def test_command_reply_topic_and_account(self):
        call("set_safe_mode", enabled=False)
        result = call("send_hook", peer=-123, account=3, topic=40, text=".test", reply_to=42,
                      reply_context={"peer": -123, "message_id": 42, "message_text": "hello"})
        self.assertEqual(result, {"strategy": "cancel"})
        self.assertEqual(SENT, [("text", -123, "hello", "[]", 42, 3, 40)])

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
        with self.assertRaises(ValueError):
            client.get_client(3).send_photo(peer, str(photo))
        with self.assertRaises(TypeError):
            client.send_photo(peer, str(photo), peer=55)
        self.assertEqual(len(SENT), 3)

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
