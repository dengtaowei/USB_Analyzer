from usbana.hardware import PRESETS, encode
import io
import json
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

from usbana.io import blocks, live
from usbana.live_filter import LiveFilter
from usbana.model import Capture, FilteredSpan, HS, Notice, Packet
from usbana.pipeline import analyze


class Link:
    def __init__(self, wire):
        self.wire = io.BytesIO(wire)
        self.writes = []

    def write(self, b):
        self.writes.append(b)

    def read(self, n):
        return self.wire.read(min(n, 17))


def feed(stream, tag=b"BLK2"):
    return Link(live.REPLY.pack(b"CAP2", 0, 16) + live.REPLY.pack(tag, 0, 0)
                + b"".join(live.REPLY.pack(tag, 0, len(b))+b for b in stream))


class IdleLive(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name)/"capture.uba"
        self.span = FilteredSpan(5, 130, 10, 1, 1, 1, 3)
        self.rows = [Packet(1, 1, bytes.fromhex("690010"), HS),
                     Notice(2, 40, "filtered", self.span),
                     Packet(6, 155, bytes.fromhex("4b0000"), HS),
                     Notice(7, 155, "gap", "fifo lost 2 packets"),
                     Packet(9, 190, b"\xd2", HS)]
        self.capture = Capture(7, 60000000, self.rows)
        self.blocks = list(blocks.blocks(self.capture, version=2))

    def test_idle_online_and_replay(self):
        link = feed(self.blocks)
        observer = LiveFilter([{"name":"in_zlp","where":{"length":0,"token":"IN"}}],
                              self.path.parent/"report")
        stats = live.record(link, self.path, 7, 43200000, observer=observer, profile="filter", bank=encode(PRESETS["idle"]))
        self.assertEqual(link.writes, [live.REQUEST.pack(b"CAP2", 0, 0),
                                       live.REQUEST.pack(b"FILT", 43200000, 7)+encode(PRESETS["idle"])])
        summary = observer.publish()
        self.assertEqual(summary["rule_hits"], {"in_zlp":0})
        with self.path.open("rb") as f:
            replay = analyze(blocks.read(f))
        for key, value in (("packets",3), ("filtered_packets",4), ("dropped_packets",2),
                           ("accounted_packets",9), ("sof_folded",1), ("lpm_nyet_groups_folded",1)):
            for report in (stats, summary, replay):
                self.assertEqual(report[key], value)
        second = json.loads((observer.directory/"seconds.jsonl").read_text())
        self.assertEqual((second["kept"], second["filtered"], second["dropped"],
                          second["last_seq"]), (3,4,2,9))
        self.assertEqual(summary["notices"], {"filtered":1, "gap":1})
        self.assertEqual(self.path.read_bytes(), b"".join(self.blocks))
        dest = self.path.parent / "replay"
        subprocess.run([sys.executable, "-m", "usbana", "replay", str(self.path),
                        "--out", str(dest)], check=True, stdout=subprocess.PIPE)
        self.assertEqual((dest / "seconds.jsonl").read_bytes(),
                         (observer.directory / "seconds.jsonl").read_bytes())

    def test_quiet_idle_still_has_coverage_counts(self):
        raw = b"".join(blocks.blocks(Capture(7, 60000000, []), version=2))
        summary = analyze(blocks.read(io.BytesIO(raw)))
        for key in ("accounted_packets", "filtered_packets", "packets", "dropped_packets"):
            self.assertEqual(summary[key], 0)

    def test_cross_second_interval_rejected_without_rules(self):
        self.rows[1] = self.rows[1]._replace(detail=self.span._replace(last_tick=60000000))
        with self.assertRaisesRegex(ValueError, "crosses PL second"):
            live.record(feed(blocks.blocks(self.capture, 2)), self.path, 7, 100, profile="filter", bank=encode(PRESETS["idle"]))
        self.assertFalse(self.path.exists())

    def test_missing_block_has_unknown_loss_in_report(self):
        rows = [Packet(i, i, bytes(32768), HS) for i in range(1, 4)]
        pieces = list(blocks.blocks(Capture(7, 60000000, rows), version=2))
        self.path.write_bytes(pieces[0] + pieces[2])
        dest = self.path.parent / "missing"
        subprocess.run([sys.executable, "-m", "usbana", "replay", str(self.path),
                        "--out", str(dest)], check=True, stdout=subprocess.PIPE)
        window = json.loads((dest / "seconds.jsonl").read_text())
        self.assertTrue(window["incomplete"])
        self.assertEqual((window["kept"], window["dropped"]), (2, 0))
        self.assertEqual(json.loads((dest / "summary.json").read_text())["notices"], {"gap": 1})

    def test_bad_archive_with_recomputed_crc(self):
        b = bytearray(self.blocks[0])
        # Block header + first 32-byte packet + 24-byte event header + last_seq.
        b[64+32+24] ^= 1
        b[60:64] = zlib.crc32(b[64:], zlib.crc32(b[:60])).to_bytes(4,"little")
        with self.assertRaisesRegex(ValueError,"filtered interval"):
            live.record(feed([b]), self.path, 7, 100, profile="filter", bank=encode(PRESETS["idle"]))
        self.assertFalse(self.path.exists())

    def test_never_silently_fall_back(self):
        old = Link(live.REPLY.pack(b"CAP2",0,0))
        with self.assertRaises(ValueError):
            live.record(old,self.path,7,100,profile="filter", bank=encode(PRESETS["idle"]))
        self.assertEqual(len(old.writes),1)
        with self.assertRaises(ValueError):
            live.record(feed(self.blocks,b"BLK1"),self.path,7,100,profile="filter", bank=encode(PRESETS["idle"]))
        self.assertFalse(self.path.exists())

    def test_profile_contract(self):
        for ms, test, profile in [(43200001,False,"filter"),(100,True,"filter"),
                                  (3600001,False,"raw"),(100,False,"watch")]:
            with self.assertRaises(ValueError):
                live.record(Link(b""),self.path,7,ms,test,profile=profile)
        with self.assertRaises(ValueError):
            list(blocks.blocks(self.capture))
        for span in (self.span._replace(reasons=2),self.span._replace(sof=0),
                     self.span._replace(wire_bytes=9),self.span._replace(last_tick=41)):
            with self.assertRaises(ValueError):
                blocks.validate_span(2,40,span)

    def test_undeclared_jump_after_span(self):
        self.rows[2]=self.rows[2]._replace(seq=8)
        with self.assertRaisesRegex(ValueError,"undeclared"):
            live.record(feed(blocks.blocks(self.capture,2)), self.path, 7, 100, profile="filter", bank=encode(PRESETS["idle"]))
        self.assertFalse(self.path.exists())
