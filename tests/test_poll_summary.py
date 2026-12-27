"""Contract checks for the non-reversible idle polling summary."""
import io
import tempfile
from pathlib import Path
from usbana.io import live
from sim.filter import token
import unittest
from usbana.contract import CAP_POLL_SUMMARY
from usbana.hardware import PRESETS, encode, effects
from usbana.io.blocks import blocks, read, validate_span
from usbana.io.commands import plan
from usbana.io.transport import REPLY
from unittest.mock import Mock
from usbana.model import Capture, FS, HS, FilteredSpan, Notice, PollSummary, Packet
from usbana.windows import Windows


class Polling(unittest.TestCase):
    def setUp(self):
        self.a = PollSummary(7 | 128, 3, 10, 100, 40, 50)
        self.b = PollSummary(7 | 256 | 2048, 1, 70, 70, 0, 0)
        self.span = FilteredSpan(9, 124, 19, 1, 0, 1, 5, (self.a, self.b))

    def test_capability_and_windows(self):
        for ms in (0, 10, 100, 1000):
            bank = encode(dict(PRESETS["smart"], nak_summary_ms=ms))
            self.assertEqual(effects(bank).nak_summary_ms, ms)
            self.assertEqual(bool(plan(7, 200, bank=bank).capability & CAP_POLL_SUMMARY), bool(ms))
        for spec in [dict(nak_summary_ms=100, sof=True),dict(in_nak=True, nak_summary_ms=250),
                     dict(PRESETS["smart"], stats_ms=100)]:
            with self.assertRaises(ValueError):
                encode(spec)

    def test_old_board_declines_before_start(self):
        link = Mock()
        link.write.return_value = 16
        link.read.return_value = REPLY.pack(b"CAP2", 0, 0xf2)
        with self.assertRaisesRegex(ValueError, "NAK summary"):
            plan(7, 1000, bank=encode(PRESETS["smart"])).negotiate(link)
        self.assertEqual(link.write.call_count, 1)
        self.assertEqual(link.write.call_args[0][0][:4], b"CAP2")

    def test_contiguous_accounting(self):
        notice = Notice(1, 10, "filtered", self.span)
        blob = b"".join(blocks(Capture(9, 60000000, [notice], 2, HS)))
        self.assertEqual(list(read(io.BytesIO(blob)).records), [notice])
        self.assertEqual(notice.as_event()["detail"]["polls"][1]["token"], "PING")
        w = Windows(io.StringIO(), 60000000)
        w.feed(notice)
        self.assertEqual((w.row["summarized_nak_pairs"], w.row["filtered"], w.row["dropped"]), (4,9,0))
        with self.assertRaises(ValueError):
            list(blocks(Capture(9, 60000000, [notice], 2, FS)))

    def test_reject_corrupt_or_ambiguous_pipes(self):
        for a in (self.a._replace(key=7), self.a._replace(key=128), self.a._replace(key=self.b.key),
                  self.a._replace(shortest=0), self.a._replace(longest=41),
                  self.a._replace(last=124), self.a._replace(pairs=2)):
            with self.assertRaises(ValueError):
                validate_span(1, 10, self.span._replace(polls=(a, self.b)), HS)

    def test_live_poll_policy(self):
        bank = encode(dict(in_nak=True, poll_address=7, nak_summary_ms=10))
        for compact in (False, True):
            for addr, ping, tick in ((7, False, 10), (8, False, 10), (7, True, 10),
                                     (8, True, 10), (7, False, 599950)):
                with self.subTest(compact=compact, addr=addr, ping=ping, tick=tick):
                    if compact:
                        rows = [Packet(1, tick, token(0xb4 if ping else 0x69, addr, 1), HS),
                                Packet(2, tick+32, bytes([0x5a]), HS, packed_nak=True)]
                    else:
                        poll = PollSummary(addr | 128 | ping << 11, 2, tick, tick+90, 90, 90)
                        span = FilteredSpan(4, tick+122, 8, 0, 0, 1, 4, (poll,))
                        rows = [Notice(1, tick, "filtered", span)]
                    data = b"".join(blocks(Capture(9, 60000000, rows, 2, HS)))
                    src = io.BytesIO(REPLY.pack(b"CAP2", 0, 0x1ff) +
                                     REPLY.pack(b"BLK2", 0, len(data)) + data)
                    link = Mock(read=src.read, write=lambda buf:len(buf))
                    with tempfile.TemporaryDirectory() as d:
                        path = Path(d)/"run.uba"
                        if ping or addr != 7 or (not compact and tick == 599950):
                            with self.assertRaisesRegex(ValueError, "unexpected NAK"):
                                live.record(link, path, 9, 100, bank=bank)
                            self.assertFalse(path.exists())
                            self.assertEqual((Path(d)/"run.uba.partial").stat().st_size, 0)
                        else:
                            live.record(link, path, 9, 100, bank=bank)
                            self.assertEqual(path.read_bytes(), data)
