"""Instrument tests. Real USB access requires USB_SCOPE_LIVE=1."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import patch
import wave

from desktop.analyzer_mcp import Client
from desktop.scope_channel import exchange
from usbana.io.blocks import blocks
from usbana.model import Capture, FS, Notice

if __package__:
    from .scope_gui import ScopeGuiTest
    from .test_iso import CLOCK, Wire, profile, token
else:
    from scope_gui import ScopeGuiTest
    from test_iso import CLOCK, Wire, profile, token

ENGINE = os.getenv("USB_SCOPE_ENGINE")
ROOT = Path(__file__).resolve().parents[1]


def trace(path, wire):
    path.write_bytes(b"".join(blocks(Capture(100, CLOCK, wire.rows, 1))))
    return str(path)


def bulk():
    w = Wire()
    w.sof()
    w.service(b'abcd', endpoint=1)
    w.put(b'\x5a')  # OUT NAK
    for reply in (b'\x5a', b'\xd2'):
        w.put(token(0xb4, 3 | 128))
        w.put(reply)
    w.service(b'abcd', endpoint=1)
    w.put(b'\x96')  # accepted by NYET
    w.service(b'abcd', endpoint=1)
    w.put(b'\xd2')  # duplicate DATA0
    w.sof()
    w.service(b'efgh', 0x4b, endpoint=1)
    w.put(b'\xd2')
    w.sof()
    w.service(b'x', endpoint=2)
    w.put(b'\xd2')
    w.sof(2)
    return w


class Rig:
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        env = patch.dict(os.environ, USB_SCOPE_HOME=str(self.home))
        env.start()
        self.addCleanup(env.stop)
        self.client = Client(client_id="alpha")
        self.launch()
        self.archive = self.run_task("archive_open", path=trace(self.home/"测试 文件.uba", bulk()))["archive_id"]
        super().setUp()

    def launch(self):
        env = os.environ.copy()
        for name in ("DISPLAY", "WAYLAND_DISPLAY", "QT_QPA_PLATFORM"):
            env.pop(name, None)
        self.proc = subprocess.Popen([ENGINE], env=env)
        self.addCleanup(self.proc.wait, timeout=10)
        self.addCleanup(self.proc.terminate)
        for _ in range(100):
            if (self.home/"engine.lock").exists() and self.proc.poll() is None:
                break
            time.sleep(.03)
        self.assertEqual(self.call("engine_status")["pid"], self.proc.pid)

    def call(self, op, **args):
        r = self.client.call(op, args)
        self.assertNotIn("error", r, (op, r.get("error")))
        return r

    def run_task(self, op, **args):
        task = self.call(op, **args)
        result = self.call("task_wait", task_id=task["task_id"])
        self.assertEqual(result["status"], "done")
        return result["result"]


@unittest.skipUnless(ENGINE, "Set USB_SCOPE_ENGINE to the native executable")
class EngineTests(Rig, unittest.TestCase):
    def test_metrics(self):
        p = dict(archive_id=self.archive, address=3, endpoint=1, direction="OUT")
        r = self.run_task("timing_analyze", **p, request_bytes=4, **{"from": "OUT_NAK", "to": "PING"})
        self.assertEqual((r["payload_bytes"], r["success_packets"], r["nyets"], r["duplicates"]), (8, 2, 1, 1))
        self.assertEqual((r["out_nak"], r["ping_nak"], r["ping_ack"], r["retries"]), (1, 1, 1, 1))
        self.assertEqual(r["request_wait"]["samples"], 1)
        self.assertEqual(r["series"]["rows"][0]["first"], 4)
        self.assertAlmostEqual(r["interval"]["p95_us"], 20/60)
        duplicate = self.run_task("throughput_analyze", **p, first=12, last=14)
        self.assertEqual((duplicate["duplicates"], duplicate["payload_bytes"]), (1, 0))
        f = self.run_task("sof_analyze", **p)
        self.assertEqual((f["sof"]["bus_idle"], f["sof"]["without_success"]), (1, 2))
        self.assertEqual([v["payload_bytes"] for v in f["series"]["rows"]], [4, 4, 0, 0])
        empty = self.run_task("throughput_analyze", archive_id=self.archive, address=97)
        self.assertFalse(empty["available"])
        self.assertNotIn("payload_bytes", empty)
        self.assertIsNone(empty["interval"])

    def test_gap_and_hid(self):
        for hz in (1000, 2000, 4000, 8000):
            w = Wire()
            for i in range(6):
                w.sof(8000//hz)
                w.service(b'ab', pid=(0xc3, 0x4b)[i%2])
                w.put(b'\xd2')
                if i == 2:
                    w.rows.append(Notice(len(w.rows)+1, w.t, "gap", "fifo lost 1 packets"))
            h = self.run_task("archive_open", path=trace(self.home/f"{hz}.uba", w))
            r = self.run_task("hid_analyze", archive_id=h["archive_id"], direction="IN", endpoint=1, expected_hz=hz)
            self.assertEqual((r["poll_hz"], r["report_hz"]), (hz, hz))
            self.assertEqual(r["report_interval"]["samples"], 4)
            self.assertFalse(r["complete"])
            self.assertNotIn("bus_idle", r["sof"])

    def test_archive_and_restart(self):
        p = dict(archive_id=self.archive)
        r = self.call("packet_query", **p, filter="pid=ACK", offset=1, limit=1, fields=["seq"])
        self.assertEqual(r["rows"], [{"seq": 14}])
        self.assertTrue(r["more"])
        self.assertEqual(self.call("transaction_query", **p, limit=1)["rows"][0]["reply"], "NAK")
        sid = self.call("session_create", goal="try")["session_id"]
        self.call("session_add_evidence", **p, session_id=sid, conclusion="retry", seq=4)
        self.proc.terminate()
        self.proc.wait()
        self.launch()
        self.assertEqual(self.call("session_result", session_id=sid)["evidence"][0]["seq"], 4)
        self.assertEqual(self.call("packet_get", **p, seq=4)["rows"][0]["pid"], "NAK")
        self.assertIn("error", self.client.call("session_add_evidence",
                      dict(**p, seq=999, session_id=sid, conclusion="invalid")))
        self.assertIn("rows", self.call("anomaly_query", **p))
        self.assertEqual(self.call("protocol_query", **p, query="transaction.reply=NAK")["total"], 2)
        dest = self.home/"raw.pcapng"
        self.run_task("archive_export", **p, path=str(dest))
        self.assertEqual(dest.read_bytes()[:4], b'\x0a\x0d\x0d\x0a')
        self.assertIn("error", self.client.call("policy_validate", {"policy": {"bad": 7}}))
        broken = self.home/"bad.uba"
        broken.write_bytes(b'UBA1')
        job = self.call("archive_open", path=str(broken))
        self.assertEqual(self.client.call("task_wait", {"task_id": job["task_id"]})["status"], "failed")
        self.assertEqual(self.call("archive_list")["total"], 1)

    def test_mcp_stdio(self):
        def msg(i, method, **params):
            return json.dumps(dict(id=i, jsonrpc="2.0", method=method, params=params))+"\n"
        data = (msg(1, "initialize")+msg(2, "tools/list")+
                msg(3, "tools/call", name="packet_get", arguments=dict(archive_id=self.archive, seq=3))+
                msg(4, "tools/call", name="archive_list", arguments=dict(limit=-1)))
        p = subprocess.run([sys.executable, ROOT/"desktop"/"analyzer_mcp.py"], text=True, input=data,
                           stdout=subprocess.PIPE, timeout=15, check=True)
        init, tools, ok, err = [json.loads(s)["result"] for s in p.stdout.splitlines()]
        self.assertEqual(init["serverInfo"]["name"], "usb-analyzer")
        self.assertIn("capture_start", {t["name"] for t in tools["tools"]})
        self.assertEqual(ok["structuredContent"]["rows"][0]["pid"], "DATA0")
        self.assertTrue(err["isError"])

    def test_audio(self):
        w = Wire(FS)
        for _ in range(20):
            w.sof()
            w.service(bytes(96))
        a = self.run_task("archive_open", path=trace(self.home/"a.uba", w),
                          streams=[profile(speed="FS", max_packet=192)])
        sid = a["archive_id"]
        r = self.call("audio_analyze", archive_id=sid)
        self.assertEqual(r["rows"][0]["audio"]["frames"], 960)
        path = self.home/"输出 音频.wav"
        self.run_task("archive_export", archive_id=sid, path=str(path))
        with wave.open(str(path)) as f:
            self.assertEqual(f.getnframes(), 960)

    @unittest.skipUnless(os.getenv("USB_SCOPE_LIVE") == "1", "Opt-in real NAV7020")
    def test_live(self):
        self.assertTrue(self.call("device_connect")["connected"])
        self.call("capture_configure", mode="RAW", duration_ms=4000)
        t = self.call("capture_start")
        key = dict(task_id=t["task_id"])
        self.call("policy_set", policy={"in_nak": True}, duration_ms=400)
        self.assertEqual(self.call("capture_status", **key)["parameters"]["mode"], "RAW")
        self.assertIn("error", Client(client_id="beta").call("capture_stop", key))
        self.assertIn("error", self.client.call("capture_start", {}))
        self.call("packet_get", archive_id=self.archive, seq=3)
        self.client = Client(client_id="alpha")
        self.call("task_cancel", **key)
        r = self.call("capture_wait", **key)
        self.assertEqual(r["status"], "cancelled")
        self.assertTrue(r["result"]["stopped"])
        self.assertTrue(self.run_task("capture_start")["packets"])
        path = self.home/"missing"/"失败 文件.uba"
        bad = self.call("capture_start", path=str(path))
        result = self.client.call("capture_wait", dict(task_id=bad["task_id"]))
        self.assertEqual(result["status"], "failed")
        self.assertIn(str(path), result["error"])
        self.assertIn("目录", result["error"])
        self.assertNotIn("Unknown error", result["error"])
        self.assertFalse(path.parent.exists())
        self.assertTrue(self.run_task("capture_start")["packets"])
        self.call("device_disconnect")


class FilterTests(ScopeGuiTest):
    def test_negative_filter_expectation(self):
        self.window.call("scope_observe", {})
        self.step("open", trace(self.folder/"filter.uba", bulk()))
        result = self.step("filter", "pid=INVALID", valid=False)
        self.assertFalse(result["review"]["expected"]["valid"])
        self.assertFalse(result["review"]["expect"]["valid"])
        self.step("reset", valid=True)
        self.step("filter", "pid=INVALID", error="valid")
        self.step("filter", "pid=IN", valid=False, error="valid")
        self.step("filter", "pid=OUT", valid=True, filter="pid=IN", error="filter")
        self.step("reset", valid=True)


@unittest.skipUnless(ENGINE and os.getenv("USB_SCOPE_GUI_EXE"), "Set USB_SCOPE_ENGINE and USB_SCOPE_GUI_EXE")
class WorkspaceTests(Rig, ScopeGuiTest):
    @unittest.skipUnless(os.getenv("USB_SCOPE_LIVE") == "1", "Opt-in real NAV7020")
    def test_coexistence(self):
        self.call("device_connect")
        self.call("capture_configure", mode="RAW", duration_ms=10000)
        task = self.call("capture_start")["task_id"]
        try:
            path = str(self.home/"测试 文件.uba")
            self.window.call("scope_observe", {})
            self.step("open", path, file=path)
            self.step("workspace", "on", aiActive=task)
            self.step("workspace", "off", file=path, busy=False)
            self.assertEqual(self.call("task_status", task_id=task)["status"], "running")
            # Exercise the local operator channel. The instrument MCP never
            # exposes these commands, and the UI test client cannot take over.
            operator = Client()
            operator.client = "@workspace"
            self.assertNotIn("error", operator.request("manual_takeover", {"task_id": task}))
            r = self.call("capture_wait", task_id=task)
            self.assertTrue(r["result"]["stopped"])
            self.assertTrue(self.call("engine_status")["manual"])
            self.assertIn("error", self.client.call("device_connect", {}))
            self.assertFalse(operator.request("manual_release", {})["manual"])
            self.assertTrue(self.call("device_connect")["connected"])
        finally:
            if self.call("engine_status")["active"]:
                self.call("capture_stop", task_id=task)
                self.call("capture_wait", task_id=task)
            self.call("device_disconnect")

    def test_review(self):
        sid = self.call("session_create", goal="USB")["session_id"]
        self.call("session_add_evidence", session_id=sid, archive_id=self.archive, seq=4, conclusion="NAK")
        self.window.call("scope_observe", {})
        self.step("workspace", "on", workspace=True)
        self.step("aiSession", sid)
        self.step("aiJump", aiPackets=True, aiSeq="4")
        self.call("view_locate", archive_id=self.archive, seq=8)
        time.sleep(.5)
        self.step("aiBack", aiSeq="4")
        self.step("aiFollow", "on", aiFollow=True)
        self.assertTrue(self.call("view_screenshot")["png"])
        self.step("aiBack", aiSeq="8")
        self.step("workspace", "off", workspace=False)

    def test_guard_same_sequence_in_different_archives(self):
        sid = self.call("session_create", goal="evidence identity")["session_id"]
        b = self.run_task("archive_open", path=trace(self.home/"another.uba", bulk()))["archive_id"]
        first, second = [self.call("session_add_evidence", session_id=sid, archive_id=archive,
                                   seq=4, conclusion="NAK")["evidence_id"] for archive in (self.archive, b)]
        self.window.call("scope_observe", {})
        self.step("workspace", "on")
        self.step("aiSession", sid)
        self.step("aiEvidence", first)
        # Another operator changes the selection after the MCP observation.
        other = exchange(self.window.pid, {"op": "aiEvidence", "value": second})
        self.assertTrue(other["checked"])
        self.step("aiJump", error="aiEvidence")
        result = self.step("aiJump", aiArchive=b, aiSeq="4")
        self.assertEqual(result["review"]["expected"]["aiArchive"], b)

    def test_follow_results_after_packet(self):
        sid = self.call("session_create", goal="compare")["session_id"]
        a, b, c = [self.run_task("archive_open", path=trace(self.home/name, bulk()),
                                 session_id=sid)["archive_id"] for name in ("a.uba", "b.uba", "c.uba")]
        inputs = [dict(archive_id=i, address=3, endpoint=1, direction="OUT") for i in (b, c)]

        def complete(op, **args):
            key = self.call(op, session_id=sid, **args)["task_id"]
            self.assertEqual(self.call("task_wait", task_id=key)["status"], "done")
            return key

        def wait_for(**want):
            deadline = time.monotonic() + 8
            while time.monotonic() < deadline:
                state = exchange(self.window.pid, {"op": "status"})
                actual = {k: state.get(k) for k in want}
                if actual == want:
                    return
                time.sleep(.05)
            self.assertEqual(actual, want)

        compare = complete("capture_compare", inputs=inputs)
        metrics = complete("throughput_analyze", **inputs[0])
        proof = self.call("session_add_evidence", session_id=sid, archive_id=a, seq=4, conclusion="NAK")
        self.window.call("scope_observe", {})
        self.step("workspace", "on")
        self.step("aiFollow", "on", aiPackets=True, aiArchive=a, aiSeq="4")
        for source, op, target in [(a, "view_compare", compare), (b, "view_compare", compare),
                                   (a, "view_show_analysis", metrics)]:
            self.call("view_locate", archive_id=source, seq=8)
            wait_for(aiPackets=True, aiLoading=False, aiArchive=source, aiSeq="8")
            self.call(op, task_id=target)
            self.assertTrue(self.call("view_screenshot")["png"])
            wait_for(aiTask=target, aiPackets=False, aiLoading=False, aiError="", aiArchive="",
                     aiSeq="", aiEvidence="", aiEvidenceCount=1)
        self.window.call("scope_observe", {})
        self.step("aiEvidence", proof["evidence_id"])
        self.step("aiJump", aiPackets=True, aiArchive=a, aiSeq="4")
        self.call("view_open", session_id=sid)
        wait_for(aiPackets=False, aiArchive="", aiSeq="")

    def test_workspace_requires_matching_schema_and_revision(self):
        self.call("session_create", goal="snapshot")
        self.call("view_open")
        self.window.call("scope_observe", {})
        self.step("workspace", "on", aiManual=False)
        self.step("aiFollow", "on", aiFollow=True)
        self.proc.terminate()
        self.proc.wait()
        main, live = self.home/"workspace.json", self.home/"activity.json"
        history = json.loads(main.read_bytes())
        update = json.loads(live.read_bytes())
        self.assertEqual((history["schema_version"], update["schema_version"]), (1, 1))
        self.assertEqual(update["revision"], history["revision"])

        def publish(path, data, expected, error=None):
            temp = path.with_suffix(".tmp")
            temp.write_text(json.dumps(data))
            temp.replace(path)
            time.sleep(.65)  # two independent 285 ms display refreshes
            state = exchange(self.window.pid, {"op": "status"})
            self.assertEqual(state["aiManual"], expected)
            if error:
                self.assertIn(error.name, state["aiWorkspaceError"])
            else:
                self.assertEqual(state["aiWorkspaceError"], "")
            return state["aiMessage"]

        publish(live, dict(update, revision="another snapshot", manual=True), False)
        missing = dict(op="view_locate", revision="missing", archive_id="missing")
        notice = publish(live, dict(update, manual=True, focus=missing), True)
        self.assertIn("无法定位", notice)
        publish(live, dict(update, schema_version=500, manual=False), True, live)
        self.assertEqual(publish(live, dict(update, manual=False), False), notice)
        publish(main, dict(history, schema_version=500), False, main)
        publish(live, dict(update, manual=True), False, main)
        self.assertEqual(publish(main, history, True), notice)
        self.assertEqual(json.loads(main.read_bytes()), history)
