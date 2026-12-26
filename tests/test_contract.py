"""Same archive vectors through the PC decoders and mock live transport."""
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from usbana.core.usb import TokenTracker
from usbana.hardware import encode
from usbana.io import blocks, live
from usbana.io.transport import REPLY
from usbana.model import Packet, Capture, Notice, HS
from usbana.pipeline import analyze


def mark(text, seq=1):
    return Notice(seq, 10, "mark", text)


def archive(rows):
    return b"".join(blocks.blocks(Capture(42, 60000000, rows, 2)))


class Link:
    def __init__(self, data):
        self.read = io.BytesIO(REPLY.pack(b"CAP2", 0, 50) +
                               REPLY.pack(b"BLK2", 0, len(data)) + data).read

    def write(self, data):
        return len(data)


class Contract(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name)

    def test_generated_files(self):
        subprocess.check_call([sys.executable, str(Path(__file__).resolve().parents[1] /
                                                   "protocol" / "generate.py"), "--check"])

    def inspect(self, data, index, filt="trigger"):
        exe = os.environ.get("USB_SCOPE_EXE")
        if not exe:
            return None
        source = self.path / ("%s.uba" % index)
        out = source.with_suffix(".json")
        source.write_bytes(data)
        proc = subprocess.run([exe, "--inspect", str(source), "--json", str(out),
                               "--filter", filt], timeout=10)
        report = json.loads(out.read_text(encoding="utf8"))
        self.assertEqual(proc.returncode, int("error" in report))
        return report

    def test_archive_invariants(self):
        omit = mark("OMIT 0 0")
        packet = Packet(1, 10, b"\xd2", HS)
        cases = [[omit, packet], [packet, mark("OMIT 1 10", 2)], [omit, mark("WINDOW 0 0 0 0")],
                 [mark("COUNTS 1 0 0 0 0 281474976710656")], [mark("RECFG 4294967296 0 0")],
                 [mark("RECFG 1 0 -1")], [mark("STAT 4097" + " 0"*20)]]
        for text in ["NOTE 9 0 0", "WATCH 9 0 0", "WINDOW 0 0 0 0", "COUNTS 1 0 0 0 0 0", "OMIT 0 0"]:
            cases.append([mark(text), mark(text)])
        for i, rows in enumerate(cases):
            with self.subTest(i=i):
                data = archive(rows)
                with self.assertRaises(ValueError):
                    analyze(blocks.read(io.BytesIO(data)))
                qt = self.inspect(data, i)
                if qt is not None:
                    self.assertIn("error", qt)

    def test_live_policy(self):
        normal = dict(in_nak=True)
        only = dict(stats_only=True, stats_ms=10)
        counters = mark("COUNTS 1 0 0 0 0 0")
        omit = mark("OMIT 0 0")
        window = dict(pre_ms=2, steps=[dict(event="ack")])
        invalid = [(normal, [omit]), (normal, [counters]), (normal, [mark("RECFG 1 2 0")]),
                   (only, [omit]), (only, [counters]), (window, [counters]),
                   (only, [mark("STAT 2183" + " 0"*24), omit, counters]),
                   (only, [Packet(1, 10, b"\xd2", HS), mark("OMIT 0 0", 2), mark(counters.detail, 2)])]
        for i, (spec, rows) in enumerate(invalid):
            target = self.path / ("%d.uba" % i)
            with self.subTest(i=i), self.assertRaises(ValueError):
                live.record(Link(archive(rows)), target, 42, 100, bank=encode(spec))
            self.assertFalse(target.exists())
        accepted = [mark("RECFG 1 0 16"), mark("RECFG 1 0 16"), omit, counters]
        report = live.record(Link(archive(accepted)), self.path/"live.uba", 42, 100, bank=encode(only))
        self.assertEqual((report["updates"], report["stats_only_packets"]), (2, 0))

    def test_association_window(self):
        for delta, inferred in [(7, True), (8, False), (64, False), (65, True)]:
            rows = [Packet(1, 0, bytes.fromhex("6987d8"), HS), Packet(2, delta, b"\x5a", HS)]
            tracker = TokenTracker(60000000)
            tracker.feed(rows[0])
            self.assertEqual(tracker.feed(rows[1]).inferred, inferred)
            qt = self.inspect(archive(rows), delta, "inferred")
            if qt is not None:
                self.assertEqual(qt["matches"], int(inferred))
