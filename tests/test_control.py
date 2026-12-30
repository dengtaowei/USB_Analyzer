"""Read-only replay of the optional USB_SCOPE_REQUIREMENTS capture bundle."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

if __package__:
    from .scope_gui import ScopeGuiTest
    from .test_iso import EXE
else:
    from scope_gui import ScopeGuiTest
    from test_iso import EXE


@unittest.skipUnless(EXE.is_file() and os.getenv("USB_SCOPE_CONTROL_DIR"),
                     "Build UsbScope and set USB_SCOPE_CONTROL_DIR to the unzipped fixtures")
class ControlAcceptance(unittest.TestCase):
    def inspect(self, name, packet, pattern=None):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(os.environ["USB_SCOPE_CONTROL_DIR"], "captures", name + ".uba")
            output = Path(folder, "result.json")
            args = [str(EXE), "--inspect", str(path), "--control", str(packet), "--json", str(output)]
            if pattern:
                args.extend(["--setup-pattern", pattern])
            subprocess.run(args, check=True, timeout=40)
            result = json.loads(output.read_text("utf8"))
            self.assertNotIn("analysis_warnings", result)
            return result

    def test_hid(self):
        exact = self.inspect("hid", 1335, "21 09 00 02 00 00 41 00")
        self.assertEqual(exact["setupHits"], [1336])
        wildcard = self.inspect("hid", 1336, "21 09 00 02 00 00 ?? ??")
        self.assertEqual(wildcard["setupHits"], [1157, 1336, 1503])
        c = exact["control"]
        self.assertEqual(c, wildcard["control"])
        self.assertEqual((c["requested"], c["attempted"], c["confirmed"]), (65, 64, 0))
        self.assertEqual((c["status"], c["last"], c["sources"]), ("STALL", 1351, [995]))
        self.assertIn("超出 1 B", c["diagnosis"])
        self.assertAlmostEqual(c["durationUs"], 130.283, places=3)
        self.assertEqual((c["next"]["last"], c["next"]["confirmed"]), (1528, 64))
        self.assertIn("Output", json.dumps(exact["traffic"]["devices"]))

    def test_context(self):
        c = self.inspect("linux-get-interface", 1349)["control"]
        self.assertEqual((c["sources"], c["last"], c["next"]["preview"]), ([757, 764], 1372, "01"))
        self.assertIn("有效接口 0、1", c["diagnosis"])
        for packet in (1308, 1964, 2622, 3269):
            c = self.inspect("linux-sequence", packet)["control"]
            self.assertEqual((c["status"], c["next"]["status"], c["next"]["preview"]), ("STALL", "OK", "01"))
            self.assertFalse(c["warning"])
        for capture, packet, reason, readback in (
            ("alt", 1351, "不支持备用设置 1", "00"), ("config", 1334, "缺少完整配置值列表", "01")
        ):
            c = self.inspect(capture, packet)["control"]
            self.assertIn(reason, c["diagnosis"])
            self.assertEqual((c["status"], c["next"]["preview"]), ("STALL", readback))
        self.assertNotIn("接口 5", self.inspect("ms", 1355)["control"]["diagnosis"])
        self.assertEqual(self.inspect("win", 1349)["control"]["code"], "REQUEST_0X0A")

    def test_long_ping(self):
        c = self.inspect("ep0-hs", 4453)["control"]
        self.assertEqual((c["pingNaks"], c["outNaks"], c["lastStage"]), (56888, 1, "data"))
        self.assertEqual(c["lastReply"], "NAK")
        self.assertLess(len(c["stages"]), 6)

    def test_compare_across_addresses(self):
        for name, packet, fixed, other, count, end in (
            ("windowsRaw", 23995, "fixReport", 3897, 142484, 3928),
            ("windowsIdle", 3870, "fixIdle", 3902, 8529, 3920)
        ):
            a = self.inspect(name, packet)["control"]
            result = self.inspect(fixed, other, a["setup"])
            b = result["control"]
            self.assertIn(other, result["setupHits"])
            self.assertNotEqual(a["address"], b["address"])
            self.assertEqual((a["status"], a["naks"]), ("INCOMPLETE", count))
            self.assertEqual((b["status"], b["last"], b["next"]["preview"]), ("STALL", end, "01"))
            if name == "windowsIdle":
                self.assertEqual(b["code"], "REQUEST_0X02")


class PolicyGuiTest(ScopeGuiTest):
    def test_policy_diagnostics(self):
        self.window.call("scope_observe", {})
        original = self.step("mode", "filter")["hardware"]
        for policy, message in [
                ({"steps": [{"event": "setup", "max_payload": 7}]}, "wLength"),
                ({"steps": [{"event": "setup", "min_payload": 9}]}, "8 B"),
                ({"steps": [{"event": "ack", "times": 0}]}, "1 至 65535"),
                ({"steps": [{"event": "ack", "times": 65536}]}, "1 至 65535"),
                ({"steps": [{"event": "reset"}], "stats_ms": 100, "pre_ms": 0}, "周期统计"),
                ({"rules": [{"action": "trigger"}]}, "endpoints"),
                ({"rules": [{"action": "trigger", "endpoints": [1], "pids": []}]}, "pids")]:
            with self.subTest(policy=policy):
                r = self.step("hardware", json.dumps(policy), error=message)
                self.assertEqual(r["hardware"], original)
                if message == "endpoints":
                    self.assertNotIn("pids", r["error"])
        self.step("hardware", '{"rules":[{"action":"trigger","endpoints":[2]}]}')

    def test_policy_editor(self):
        self.window.call("scope_observe", {})
        self.step("mode", "filter")
        old = self.step("preset", "smart")["hardware"]
        self.step("policy", "filter", policyPage="filter")
        self.step("policy", "trigger")
        error = self.step("triggerSource", "data", policyDraft="")["policyError"]
        self.assertIn("DATA", error)
        self.step("applyPolicy", error=error)
        self.step("triggerSource", "advanced", policyError="")
        self.step("watchEvent", "nak")
        self.step("policy", "window")
        self.step("policy", "manage")
        self.step("policy", "cancel", hardware=old)
        self.step("hardware", '{"bad":1}', error="未知硬件字段")
        self.step("policy", "trigger", hardware=old, triggerSource="none")
        self.step("triggerSource", "bus")
        hardware = json.loads(self.step("applyPolicy", policyPage="")["hardware"])
        self.assertEqual(hardware["steps"][0]["event"], "reset")
        self.assertEqual(hardware["nak_summary_ms"], 100)
        self.step("preset", "uvc")
        self.step("policy", "filter", triggerSource="data")
        self.step("applyPolicy", preset="uvc")


@unittest.skipUnless(os.getenv("USB_SCOPE_CONTROL_DIR"), "Optional Sagitta fixtures")
class ControlGuiTest(ScopeGuiTest):
    def test_preview_draft(self):
        source = Path(os.environ["USB_SCOPE_CONTROL_DIR"])
        self.window.call("scope_observe", {})
        self.step("open", source / "captures/windowsRaw.uba")
        self.step("mode", "filter")
        self.step("policy", "trigger")
        self.step("triggerSource", "setup")
        draft = self.step("policy", "manage")["policyDraft"]
        self.assertEqual(json.loads(draft)["pre_ms"], 160)
        preview = self.step("preview")
        self.assertIn("规则命中", preview["estimate"])
        self.assertGreater(preview["policyPreview"]["estimatedBytes"], 0)
        self.step("applyPolicy", hardware=draft)
        self.step("policy", "trigger", triggerSource="setup")
        self.step("policy", "cancel")
        self.step("preset", "traffic")
        self.step("policy", "manage")
        self.step("preview", error="仅统计模式")

    def test_raw_shortcut_inherits_saved_policy(self):
        self.window.call("scope_observe", {})
        source = Path(os.environ["USB_SCOPE_CONTROL_DIR"])
        self.step("open", source / "captures/hid.uba")
        for preset in ("quiet", "uac"):
            self.step("mode", "filter")
            original = self.step("preset", preset)["hardware"]
            self.step("mode", "raw", hardware=original)
            updated = json.loads(self.step("setupTrigger", 1335, mode="filter")["hardware"])
            self.assertEqual(updated.pop("steps")[0]["event"], "setup")
            self.assertEqual((updated.pop("pre_ms"), updated.pop("post_ms")), (160, 180))
            self.assertEqual(updated, json.loads(original))

    def test_control_actions(self):
        source = Path(os.environ["USB_SCOPE_CONTROL_DIR"])
        self.window.call("scope_observe", {})
        self.step("open", source / "captures/hid.uba")
        c = self.step("controlTransfer", 1336)["control"]
        self.assertEqual(c["next"]["last"], 1528)
        policy = self.step("setupTrigger", 1335, mode="filter", busy=False)["hardware"]
        self.assertEqual(json.loads(policy), json.loads((source / "triggers/hid.json").read_text()))
        self.assertEqual(self.step("previewSetup")["setupPreview"]["data0"], [1336])
        wildcard = self.step("previewSetup", "21 09 00 02 00 00 ?? ??")
        self.assertEqual(wildcard["setupPreview"]["data0"], [1157, 1336, 1503])
        png = self.folder / "控制传输 证据.png"
        self.step("exportControl", png)
        image = png.read_bytes()
        self.assertTrue(image.startswith(b"\x89PNG"))
        self.step("exportControl", png, error="新的文件名")
        self.assertEqual(image, png.read_bytes())
        self.step("controlStage", "source", seq="995")
        self.step("controlTransfer", 1335)
        self.step("nextControl")
        self.step("controlStage", "last", seq="1528")
