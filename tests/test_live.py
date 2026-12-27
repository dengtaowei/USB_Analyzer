import io
import tempfile
import unittest
from pathlib import Path

from usbana.io import blocks, live
from usbana.live_filter import LiveFilter
from usbana.model import Capture, Packet, Notice, HS


class Feed:
    def __init__(self, data):
        self.f = io.BytesIO(data)

    def write(self, data):
        self.cmd = data

    def read(self, n):
        return self.f.read(min(n, 73))


class Live(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.out = Path(tmp.name) / "test.uba"

    def build(self, rows, run=8):
        self.raw = list(blocks.blocks(Capture(run, 60000000, rows)))
        return live.REPLY.pack(b"BLK1", 0, 0) + b"".join(
            live.REPLY.pack(b"BLK1", 0, len(b)) + b for b in self.raw)

    def test_multiblock(self):
        feed = Feed(self.build(Packet(i, i*256, b"\xd2", HS) for i in range(1,3000)))
        report = live.record(feed, self.out, 8, 500, True)
        self.assertEqual(feed.cmd, live.REQUEST.pack(b"TST1", 500, 8))
        self.assertEqual(report["packets"], 2999)
        self.assertEqual(self.out.read_bytes(), b"".join(self.raw))

    def test_gap(self):
        feed = Feed(self.build([Packet(1, 1, b"x", HS), Notice(2, 2, "gap", "fifo lost 2 packets"),
                                Packet(4, 6, b"y", HS)]))
        report = live.record(feed, self.out, 8, 500)
        self.assertEqual(report["dropped_packets"], 2)

    def test_pressure_requires_opt_in_and_matching_clock(self):
        prefix = [Packet(1, 260, b"\xd2", HS), Notice(2, 260, "gap", "fifo lost 2 packets")]
        rows = prefix + [Packet(4, 1028, b"\xd2", HS)]
        def capture(name, records, allow=True):
            return live.record(Feed(self.build(records)), self.out.parent/name, 8, 500,
                               test=True, allow_test_gaps=allow)
        with self.assertRaisesRegex(ValueError, "gap"):
            capture("strict", rows, False)
        with self.assertRaisesRegex(ValueError, "mismatch"):
            capture("bad", prefix + [Packet(4, 1027, b"\xd2", HS)])
        with self.assertRaisesRegex(ValueError, "trailing"):
            capture("tail", prefix)
        self.assertEqual(capture("valid", rows)["dropped_packets"], 2)

    def test_corrupt(self):
        buf = self.build([Packet(1, 1, b"x", HS)])
        with self.assertRaisesRegex(ValueError, "CRC"):
            live.record(Feed(buf[:-1]+b"z"), self.out, 8, 500)
        self.assertFalse(self.out.exists())

    def test_no_last(self):
        buf = self.build([Packet(1, 1, b"x", HS)])
        with self.assertRaisesRegex(ValueError, "interrupted"):
            live.record(Feed(buf[:-50]), self.out, 8, 500)
        self.assertFalse(self.out.exists())

    def test_independent_filter(self):
        observer = LiveFilter([{"name": "acks", "where": {"pid": "ACK"}}],
                              self.out.parent / "filter")
        feed = Feed(self.build([Packet(1, 45, b"\xd2", HS), Packet(2, 68, b"\x5a", HS)]))
        live.record(feed, self.out, 8, 500, observer=observer)
        summary = observer.publish()
        self.assertEqual(summary["rule_hits"], {"acks": 1})
        self.assertEqual(summary["packets"], 2)
        self.assertEqual(self.out.read_bytes(), b"".join(self.raw))
