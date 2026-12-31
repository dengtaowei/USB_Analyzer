"""Offline fault injection against a private Engine directory."""
import hashlib
import json
import os
import subprocess
from pathlib import Path
import time
import unittest
import uuid

from usbana.io.blocks import blocks, read
from usbana.model import Capture

if __package__:
    from .test_analyzer import ENGINE, Rig, Wire, Notice, trace
else:
    from test_analyzer import ENGINE, Rig, Wire, Notice, trace


def wait_until(probe, timeout=5):
    deadline = time.monotonic()+timeout
    while time.monotonic()<deadline:
        value = probe()
        if value:
            return value
        time.sleep(.02)
    raise AssertionError("Timed out waiting for Engine")


@unittest.skipUnless(ENGINE, "Set USB_SCOPE_ENGINE to the native executable")
class IntegrityTests(Rig, unittest.TestCase):
    def setUp(self):
        super().setUp()
        self.sid = self.call("session_create", goal="integrity")["session_id"]
        self.ref = dict(session_id=self.sid, archive_id=self.archive, seq=4, conclusion="NAK")

    def evidence(self):
        return json.loads((self.home/"workspace.json").read_bytes())["sessions"][self.sid].get("evidence", [])

    def post(self, key, op, **args):
        target = self.home/"in"/(key+".json")
        tmp = target.with_suffix(".tmp")
        tmp.write_text(json.dumps(dict(op=op, client="alpha", created=time.time()*1000, args=args)))
        tmp.replace(target)
        return self.home/"out"/target.name

    def test_reply_failure_does_not_replay_evidence(self):
        key = str(uuid.uuid4())
        blocked = self.home/"out"/(key+".json")
        blocked.mkdir()
        self.post(key, "session_add_evidence", **self.ref)
        wait_until(self.evidence)
        # Only this receipt is blocked. Other requests must make progress.
        status = self.post(str(uuid.uuid4()), "engine_status")
        time.sleep(.36)
        during, responsive = len(self.evidence()), status.exists()
        blocked.rmdir()
        wait_until(blocked.is_file)
        result = json.loads(blocked.read_bytes())
        self.assertEqual((during, len(self.evidence()), responsive), (1, 1, True))
        self.assertEqual(self.evidence(), [result])
        self.assertEqual(result["evidence_id"], key)
        blocked.unlink()
        self.proc.terminate()
        self.proc.wait()
        self.launch()
        self.post(key, "session_add_evidence", **self.ref)
        wait_until(blocked.is_file)
        self.assertEqual(json.loads(blocked.read_bytes()), result)
        self.assertEqual(self.evidence(), [result])

    def test_evidence_tick_bounds(self):
        for params in (dict(end_tick=7559), dict(start_tick=7561), dict(start_tick=0, end_tick=1),
                       dict(last=8, end_tick=7560)):
            result = self.client.call("session_add_evidence", dict(self.ref, **params))
            self.assertIn("error", result)
        self.assertFalse(self.evidence())
        for params in (dict(start_tick=7560), dict(end_tick=7560), dict(start_tick=7560, end_tick=7560)):
            self.assertEqual(self.call("session_add_evidence", **self.ref, **params)["tick"], 7560)

    def test_page_end_metadata_and_gap(self):
        w = Wire()
        for _ in range(200504):
            w.put(b'\xd2')
        for _ in range(2):
            w.service(b'abcd', endpoint=1)
            w.put(b'\xd2')
        original = w.rows
        seq = 200508
        mark = Notice(seq, original[seq-1].ticks, "mark", "note")
        across = Notice(seq, mark.ticks, "mark", "note next")
        gap = Notice(seq, mark.ticks, "gap", "gap")
        for i, markers in enumerate(([], [mark], [across], [mark, gap])):
            w.rows = original[:seq-1] + markers + original[seq-1:]
            a = self.run_task("archive_open", path=trace(self.home/f"p{i}.uba", w))
            self.assertEqual(a["pages"], 2)
            r = self.run_task("throughput_analyze", archive_id=a["archive_id"],
                              address=3, endpoint=1, direction="OUT")
            with self.subTest(layout=i):
                self.assertEqual((r["payload_bytes"], r["duplicates"], r["complete"]),
                                 (8, 0, False) if gap in markers else (4, 1, False))
                for key in ("archive_id", "parameters"):
                    r.pop(key)
                if i == 0:
                    reference = r
                    proof = self.call("session_add_evidence", session_id=self.sid, archive_id=a["archive_id"],
                                      seq=seq-1, last=seq, start_tick=mark.ticks-20, end_tick=mark.ticks,
                                      conclusion="cross-page")
                    self.assertEqual((proof["tick"], proof["last_tick"]), (mark.ticks-20, mark.ticks))
                elif gap not in markers:
                    self.assertEqual(r, reference)

    def test_commit_failure_has_no_ghost_record(self):
        path = self.home/"workspace.json"
        saved = path.with_suffix(".save")
        path.rename(saved)
        path.mkdir()
        try:
            rejected = self.client.call("session_add_evidence", self.ref)
            self.assertIn("error", rejected)
            self.assertFalse(self.call("session_result", session_id=self.sid).get("evidence"))
        finally:
            path.rmdir()
            saved.rename(path)
        accepted = self.call("session_add_evidence", **self.ref)
        self.assertEqual(self.evidence(), [accepted])

    def test_durable_changes_are_atomic(self):
        cfg = self.call("capture_configure", duration_ms=1200)["configuration"]
        preset = self.call("policy_presets")["presets"][0]
        history = self.home/"workspace.json"
        original = json.loads(history.read_bytes())
        self.assertEqual(original["configs"]["alpha"], cfg)
        self.assertTrue(self.call("policy_validate", policy=preset.get("policy", preset))["valid"])
        baseline = self.call("view_open", session_id=self.sid)["focus"]
        saved = history.rename(history.with_suffix(".keep"))
        history.mkdir()
        try:
            for op, args in [
                ("session_create", dict(goal="ghost")),
                ("session_update", dict(session_id=self.sid, goal="ghost")),
                ("session_add_evidence", self.ref),
                ("capture_configure", dict(duration_ms=3400)),
                ("policy_set", dict(policy=preset.get("policy", preset))),
                ("throughput_analyze", dict(archive_id=self.archive)),
            ]:
                with self.subTest(op=op):
                    rejected = self.client.call(op, args)
                    self.assertIn("保存失败", rejected["error"])
                    self.assertEqual(self.call("policy_get")["next"], cfg)
                    self.assertEqual(self.call("session_list")["total"], 1)
                    session = self.call("session_result", session_id=self.sid)
                    self.assertEqual(session["goal"], "integrity")
                    self.assertFalse(session.get("evidence"))
                    self.assertEqual(self.call("task_list")["total"], len(original["tasks"]))
                    self.assertEqual(json.loads((self.home/"activity.json").read_bytes())["focus"], baseline)
            self.client.client = "@workspace"
            self.assertTrue(self.client.request("manual_takeover", {})["manual"])
            self.assertFalse(self.client.request("manual_release", {})["manual"])
        finally:
            self.client.client = "alpha"
            history.rmdir()
            saved.rename(history)
        # A later successful commit must not resurrect rejected edits.
        self.call("session_update", session_id=self.sid, step="saved")
        self.proc.terminate()
        self.proc.wait()
        self.launch()
        self.assertEqual(self.call("session_list")["total"], 1)
        session = self.call("session_result", session_id=self.sid)
        self.assertEqual((session["goal"], session["step"]), ("integrity", "saved"))
        self.assertFalse(session.get("evidence"))
        self.assertEqual(self.call("policy_get")["next"], cfg)
        self.assertEqual(self.call("task_list")["total"], len(original["tasks"]))

    def test_delivery_failure_is_bounded_and_queryable(self):
        key = str(uuid.uuid4())
        blocked = self.home/"out"/(key+".json")
        blocked.mkdir()
        self.post(key, "session_add_evidence", **self.ref)
        wait_until(self.evidence)
        wait_until(lambda: self.call("engine_status")["receipts"]["dropped"], 8)
        status = self.call("engine_status")["receipts"]
        self.assertEqual(status["pending"], 0)
        self.assertEqual(status["last_failure"]["request_id"], key)
        self.assertTrue(status["last_failure"]["exhausted"])
        self.assertEqual(len(self.evidence()), 1)

    def test_history_does_not_change_for_view_or_control(self):
        snapshot = self.home/"workspace.json"
        original = snapshot.read_bytes()
        self.call("archive_list")
        focus = self.call("view_locate", archive_id=self.archive, seq=4)["focus"]
        self.client.client = "@workspace"
        self.assertTrue(self.client.request("manual_takeover", {})["manual"])
        activity = json.loads((self.home/"activity.json").read_bytes())
        self.assertEqual(activity["focus"], focus)
        self.assertEqual(activity["revision"], json.loads(original)["revision"])
        self.assertEqual(snapshot.read_bytes(), original)
        self.proc.terminate()
        self.proc.wait()
        self.launch()
        self.assertTrue(self.call("engine_status")["manual"])
        self.assertFalse(self.client.request("manual_release", {})["manual"])

    def test_only_one_outstanding_screenshot(self):
        a, b = [str(uuid.uuid4()) for _ in range(2)]
        first = self.post(a, "view_screenshot")
        wait_until(first.is_file)
        second = self.post(b, "view_screenshot")
        wait_until(second.is_file)
        self.assertTrue(json.loads(first.read_bytes())["requested"])
        self.assertIn("error", json.loads(second.read_bytes()))
        self.assertEqual(json.loads((self.home/"screenshot.request").read_bytes())["id"], a)

    def test_restart_between_commit_and_receipt(self):
        key = str(uuid.uuid4())
        target = self.home/"out"/(key+".json")
        target.mkdir()
        self.post(key, "session_add_evidence", **self.ref)
        wait_until(self.evidence)
        self.proc.terminate()
        self.proc.wait()
        target.rmdir()
        self.launch()
        self.post(key, "session_add_evidence", **self.ref)
        wait_until(target.is_file)
        self.assertEqual(self.evidence(), [json.loads(target.read_bytes())])

    def test_reindex_detects_replacement_with_same_file_attributes(self):
        info = self.call("archive_info", archive_id=self.archive)
        src = Path(info["local_path"])
        stat = src.stat()
        self.assertEqual(info["sha256"], hashlib.sha256(src.read_bytes()).hexdigest())
        self.assertEqual(info["run_id"], "100")
        self.assertEqual(info["uba_version"], 1)
        self.assertEqual(self.call("capture_validate", mode="RAW")["validation_scope"], "local")
        with src.open("rb") as file:
            capture = read(file)
            other = b"".join(blocks(Capture(101, capture.hz, capture.records, capture.version)))
        self.assertEqual(len(other), stat.st_size)
        src.write_bytes(other)
        os.utime(src, ns=(stat.st_atime_ns, stat.st_mtime_ns))
        self.proc.terminate()
        self.proc.wait()
        self.launch()
        self.assertIn("内容已变化", self.client.call("packet_get", dict(archive_id=self.archive, seq=4))["error"])

    def test_unknown_workspace_version_is_not_overwritten(self):
        self.proc.terminate()
        self.proc.wait()
        history = self.home/"workspace.json"
        state = json.loads(history.read_bytes())
        state["schema_version"] = 999
        future = json.dumps(state).encode()
        history.write_bytes(future)
        failed = subprocess.run([ENGINE], capture_output=True, timeout=10)
        self.assertNotEqual(failed.returncode, 0)
        self.assertEqual(history.read_bytes(), future)
        del state["schema_version"]
        history.write_text(json.dumps(state))
        self.launch()
        self.assertEqual(self.call("session_result", session_id=self.sid)["goal"], "integrity")
        self.assertEqual(json.loads(history.read_bytes())["schema_version"], 1)
