import io
import json
import os
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

from usbana.io import blocks, live, pcapng
from usbana.hardware import encode, PRESETS
from usbana.io.commands import plan
from usbana.model import Capture, Packet, HS, Notice, FilteredSpan
from usbana.core.usb import decode
from usbana.pipeline import analyze
from usbana.filters import compile_rules
from sim.filter import token


class Link:
    def __init__(self, wire):
        self.wire = io.BytesIO(wire)
        self.writes = []

    def write(self, b):
        self.writes.append(b)

    def read(self, n):
        return self.wire.read(min(n, 23))


class FilterPairs(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name)/"run.uba"
        self.rows = [
            Packet(1, 10, token(0x69, ep=0), HS),
            Packet(2, 41, b"\x5a", HS, packed_nak=True),
            Packet(3, 100, token(0x69), HS),
            Packet(4, 131, b"\xc3"+bytes(range(14)), HS, original=1027,
                   suffix=bytes(range(14,28))),
            Packet(5, 1200, b"\xd2", HS)]
        self.cap = Capture(88, 60000000, self.rows, 2)
        self.blob = b"".join(blocks.blocks(self.cap))
        self.spec = dict(in_nak=True, ping_nak=True,
                         rules=[dict(action="slice", direction="in", endpoints=[1], mask=16384)])

    def test_config(self):
        self.assertEqual(encode(self.spec)[:8], struct.pack("<II", 12, 0xffffffff))
        self.assertEqual(encode({"in_nak": True, "poll_address": 127, "rules": []}),
                         struct.pack("<II", 127<<4 | 4, 0xffffffff) + bytes(64))
        for spec in ([], {}, {"ep":1}, {"rules": None}, {"in":[1]}, {"out":[16]},
                     {"sof":1}, {"rules":[dict(action="slice", endpoints=[True])]},
                     {"poll_address":128,"lpm":True}, {"lpm":True,"mask":3}):
            with self.assertRaises(ValueError):
                encode(spec)

    def test_presets(self):
        self.assertEqual(plan(1, 100).profile, "raw")
        self.assertEqual(plan(1, 100, profile="filter").request[16:], encode(PRESETS["poll"]))
        for k, spec in PRESETS.items():
            with self.subTest(preset=k):
                bank = encode(spec)
                capture = plan(1, 100, bank=bank)
                self.assertEqual(capture.request, live.REQUEST.pack(b"FILT", 100, 1)+bank)
                extended = "steps" in spec or "stats_ms" in spec
                self.assertEqual((capture.profile, capture.capability, len(bank)),
                                 ("filter", (48 if extended else 16) |
                                  (256 if spec.get("nak_summary_ms") else 0), 264 if extended else 72))
                with self.assertRaises(ValueError):
                    plan(1, 100, profile="raw", bank=bank)

    def test_roundtrip_and_filter(self):
        self.assertEqual(list(blocks.read(io.BytesIO(self.blob)).records), self.rows)
        rules = compile_rules([{"name":"length","where":{"length":1024}},
                               {"name":"head","bytes":"00 01"},
                               {"name":"tail","bytes":"0e 0f","offset":1010},
                               {"name":"hole","bytes":"0d 0e","offset":13}])
        summary = analyze(self.cap, rules)
        self.assertEqual(summary["rule_hits"],dict(length=1,head=1,tail=1,hole=0))
        self.assertEqual(summary["errors"], {})
        self.assertEqual(summary["omitted_payload_bytes"], 996)
        self.assertEqual(summary["accounted_packets"],5)
        f = io.BytesIO()
        writer = pcapng.Writer(f, self.cap.hz)
        pos = f.tell()
        writer.write(self.rows[3])
        self.assertEqual(struct.unpack_from("<II",f.getvalue(),pos+20),(15,1027))

    def test_retained_ranges(self):
        data = decode(self.rows[3])
        self.assertEqual(data.retained_payload(12, 2), b"\x0c\x0d")
        self.assertEqual(data.retained_payload(1010, 2), b"\x0e\x0f")
        for offset, size in ((13, 2), (14, 1), (1009, 2), (1023, 2), (-1, 1)):
            self.assertIsNone(data.retained_payload(offset, size))
        full = data._replace(packet=Packet(1, 0, b"\xc3xyz00", HS), payload=b"xyz")
        self.assertEqual(full.retained_payload(1, 2), b"yz")
        self.assertIsNone(full.retained_payload(1, 3))
        self.assertEqual(full.packet.omitted_payload, 0)

    def test_effects_must_match_negotiated_policy(self):
        def link(blob):
            return Link(live.REPLY.pack(b"CAP2", 0, 16) +
                        live.REPLY.pack(b"BLK2", 0, len(blob)) + blob)
        with self.assertRaisesRegex(ValueError, "unexpected FILTER"):
            live.record(link(self.blob), self.path, 88, 200, bank=encode({"in_nak":True}))
        with self.assertRaisesRegex(ValueError, "unexpected FILTER"):
            live.record(link(self.blob), self.path.with_suffix(".slice"), 88, 200,
                        bank=encode({"rules":self.spec["rules"]}))
        span = Notice(1, 10, "filtered", FilteredSpan(1, 10, 3, 1, 0, 1, 1))
        blob = b"".join(blocks.blocks(Capture(88, 60000000, [span], 2)))
        with self.assertRaisesRegex(ValueError, "unexpected filtered"):
            live.record(link(blob), self.path.with_suffix(".lpm"), 88, 200,
                        bank=encode({"lpm":True}))
        self.assertFalse(self.path.exists())
        result = live.record(link(blob), self.path.with_suffix(".sof"), 88, 200,
                             bank=encode({"sof":True}))
        self.assertEqual(result["sof_folded"], 1)
        bad = link(self.blob)
        with self.assertRaises(ValueError):
            live.record(bad, self.path, 88, 200, bank=bytes(12))
        self.assertFalse(bad.writes)

    def test_malformed(self):
        good = token(0x69)+struct.pack("<BBH",0xc3,30,67)+bytes(28)
        for body in (good[:-1], good+b"x", token(0x69,ep=0)+good[3:],
                     token(0x2d)+good[3:], token(0x69)+b"\x5a"+good[4:],
                     good[:4]+b"\x05"+good[5:], good[:5]+b"\x3f\x00"+good[7:],
                     good[:2]+bytes([good[2]^8])+good[3:]):
            with self.assertRaises(ValueError):
                blocks.expand_pair(2,10,body)
        with self.assertRaises(ValueError):
            list(blocks.blocks(self.cap,1))

    def test_negotiation(self):
        bank = encode(self.spec)
        old = Link(live.REPLY.pack(b"CAP2",0,3))
        with self.assertRaisesRegex(ValueError,"FILTER"):
            live.record(old,self.path,88,200,bank=bank)
        self.assertEqual(len(old.writes),1)
        link = Link(live.REPLY.pack(b"CAP2",0,18) +
                    live.REPLY.pack(b"BLK2",0,len(self.blob))+self.blob)
        result = live.record(link,self.path,88,200,bank=bank)
        self.assertEqual(link.writes[1],live.REQUEST.pack(b"FILT",200,88)+bank)
        self.assertEqual(result["packed_nak_pairs"],1)
        self.assertEqual(result["sliced_packets"],1)
        self.assertEqual(result["dropped_packets"],0)
        self.assertEqual(self.path.read_bytes(),self.blob)

    def test_qt(self):
        exe = Path(os.getenv("USB_SCOPE_EXE","build/qt/UsbScope/UsbScope.exe"))
        if not exe.is_file():
            self.skipTest("Qt build unavailable")
        self.path.write_bytes(self.blob)
        report = self.path.with_suffix(".json")
        r = subprocess.run([str(exe),"--inspect",str(self.path),"--json",str(report),
                            "--filter","ep=1 len=1024 check=PL_OK data=0e:0f",
                            "--hardware","examples/stream.json"])
        s = json.loads(report.read_text(encoding="utf-8"))
        self.assertEqual(r.returncode,0,s)
        self.assertEqual(s["hardware"],encode(self.spec).hex())
        self.assertEqual((s["matches"],s["packets"],s["sliced"],s["packedNak"]),(1,5,1,1))
        self.assertEqual((s["gaps"],s["errors"]),(0,0))
