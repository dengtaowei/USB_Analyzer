"""Raw and filtered archives share the same independent BUS1 time axis."""
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest import mock
from sim.host_pm import cycle

from usbana.io import blocks
from usbana.model import Capture, Packet, Notice, FS, HS
from usbana.pipeline import analyze
from usbana.core.bus import intervals
from usbana.hardware import PRESETS, encode
from usbana import contract
from usbana.core.timeline import BusTimeline
from usbana.model import Decoded


def bus(k, a, b, f, seq=1):
    return Notice(seq, b, "mark", "BUS %d %d %d %d" % (k, a, b, f))


def demo(version=1):
    # Metadata may precede older DMA packets, even with a retained window.
    rows = [bus(2, 1000, 196600, 9), bus(2, 1000, 6001000, 8),
            bus(3, 6001000, 6001150, 9), bus(3, 6001000, 7201000, 8),
            bus(4, 196000, 7201250, 0), Packet(1, 5, b"\xd2", HS),
            bus(1, 9000000, 9195600, 25, 2), bus(1, 9000000, 9300000, 26, 2)]
    return Capture(4410, 60000000, rows, version, HS)


class PowerTest(unittest.TestCase):
    @mock.patch.object(Path, "glob")
    def test_restore_on_failure_and_success(self, glob):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            dev = root/"devices"/"1-4"
            (dev/"power").mkdir(parents=True)
            glob.return_value = [dev/"iface"]
            (dev/"iface").mkdir()
            fields = {"devnum":"23", "idVendor":"1234", "idProduct":"0001", "speed":"12",
                      "iface/bInterfaceClass":"03", "power/control":"on",
                      "power/autosuspend_delay_ms":"2000", "power/runtime_status":"active"}
            for name, value in fields.items():
                (dev/name).write_text(value)
            with self.assertRaises(RuntimeError):
                cycle("1-4", "1234:0002", root=root)
            with self.assertRaises(ValueError):
                cycle("1-4", "1234:0001", root=root, release_hid=True)
            with mock.patch("builtins.print"), self.assertRaises(RuntimeError):
                cycle("1-4", "1234:0001", timeout_ms=100, root=root)
            self.assertEqual((dev/"power/control").read_text(), "on")
            self.assertEqual((dev/"power/autosuspend_delay_ms").read_text(), "2000")
            def respond(_):
                online = (dev/"power/control").read_text() == "on"
                (dev/"power/runtime_status").write_text("active" if online else "suspended")
            with mock.patch("builtins.print"), mock.patch("sim.host_pm.time.sleep", respond):
                cycle("1-4", "1234:0001", root=root)
            for name, value in fields.items():
                self.assertEqual((dev/name).read_text(), value)
            (dev/"iface/bInterfaceClass").write_text("08")
            with self.assertRaises(ValueError):
                cycle("1-4", "1234:0001", root=root)


class BusTest(unittest.TestCase):
    def test_pending_evidence_and_late_intervals_across_checkpoints(self):
        t = BusTimeline(60000000, limit=2)
        def frame(n):
            t.packet(Decoded(Packet(n, n*600000, b"", FS), "SOF", "OK", frame=n))
        frame(1)
        frame(2)
        first = t.snapshot()
        t.observe(dict(event="resume", start_tick=600001, end_tick=1200000))
        t.observe(dict(event="suspend", start_tick=600000, end_tick=600001))
        frame(3)
        second = t.snapshot()
        self.assertEqual(first["sof_breaks"][0]["reason"], "SOF_GAP")
        self.assertEqual([g["reason"] for g in second["sof_breaks"]], ["SUSPEND_RESUME", "SOF_GAP"])
        for n in range(3):
            t.observe(dict(event="hs_blind", start_tick=1800000+n, end_tick=1800100+n))
        frame(4)
        last = t.snapshot()
        self.assertEqual((last["omitted_intervals"], last["omitted_breaks"]), (1, 1))
        self.assertEqual(last["sof_breaks"][-1]["reason"], "HS_BLIND")
        self.assertEqual(last["correlated"], 1)

    def test_archive(self):
        for ver in (1, 2):
            blob = b"".join(blocks.blocks(demo(ver)))
            rows = list(intervals(blocks.read(io.BytesIO(blob))))
            self.assertEqual([r["duration_ms"] for r in rows[:2]], [100, 20])
            self.assertTrue(rows[-1]["clipped"] and rows[-1]["estimated"])
            result = analyze(blocks.read(io.BytesIO(blob)))
            self.assertEqual(result["bus_events"], dict(suspend=1, resume=1, hs_blind=1, reset=1))
            self.assertEqual(result["hs_blind_ticks"], 7005250)
            self.assertEqual(result["packets"], 1)

    def test_bad_edge(self):
        for rows in ([bus(1, 0, 151, 1)], [bus(4, 0, 151, 1)], [bus(5, 1, 4, 0)],
                     [bus(2, 5, 100, 1), bus(2, 5, 99, 0)],
                     [bus(1, 0, 151, 17), bus(1, 0, 152, 0)],
                     [bus(3, 0, 151, 1), bus(2, 0, 200, 0)]):
            cap = Capture(1, 60000000, rows, 1, FS)
            with self.assertRaises(ValueError):
                analyze(cap)
            with self.assertRaises(ValueError):
                list(intervals(cap))

    def test_presets(self):
        for event in ("reset", "suspend", "resume"):
            code = getattr(contract, "EV_" + event.upper())
            self.assertEqual(encode(PRESETS[event])[88] & 31, code)
            with self.assertRaises(ValueError):
                encode({"steps":[{"event":event,"endpoint":1}]})

    @unittest.skipUnless(os.getenv("USB_SCOPE_EXE"), "set USB_SCOPE_EXE for Qt replay")
    def test_qt(self):
        with tempfile.TemporaryDirectory() as d:
            src = Path(d)/"demo.uba"
            out = Path(d)/"out.json"
            src.write_bytes(b"".join(blocks.blocks(demo())))
            subprocess.run([os.environ["USB_SCOPE_EXE"], "--inspect", str(src),
                            "--json", str(out)], check=True)
            r = json.loads(out.read_text(encoding="utf8"))
            self.assertEqual(r["busEvents"], 4)
            self.assertEqual(r["blindTicks"], 7005250)
            self.assertEqual(r["busIntervals"][1]["ticks"], 1200000)
