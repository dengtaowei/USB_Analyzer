import csv
import io
import json
import struct
import unittest
from pathlib import Path

from usbana.core.usb import TokenTracker, decode
from usbana.filters import compile_rules
from usbana.io import blocks, uan1, pcapng
from usbana.model import Capture, Notice, Packet, HS
from usbana.pipeline import analyze
from usbana.plugins.bot import annotate

ROOT = Path(__file__).resolve().parents[1]
LAB = ROOT.parent/"Z7020_USB_OTG"/"analyzer"/"probe"
HZ = 60000000
RULES = compile_rules(json.loads((ROOT/"examples"/"rules.json").read_text(encoding="utf-8")))


def pkt(i, text, err=False):
    return Packet(i, 20*i, bytes.fromhex(text), HS, err)


def wrap(records):
    return b"".join(blocks.blocks(Capture(7, HZ, records)))


def replay(records, plugins=()):
    out = []
    result = analyze(Capture(7, HZ, records), RULES, plugins, lambda *args: out.append(args))
    return result, out


class WireTests(unittest.TestCase):
    def test_roundtrip(self):
        records = [pkt(1,"690010"), Notice(2,21,"mark","启动"),
                   pkt(2,"4b0000"), pkt(3,"d2",True), Notice(4,100,"reset")]
        b = wrap(records)
        self.assertEqual(len(b) % 8, 0)
        self.assertEqual(b[:8],b"UBA1\x01\x00\x40\x00")
        decoded = blocks.read(io.BytesIO(b))
        self.assertEqual((decoded.run,decoded.hz), (7,HZ))
        self.assertEqual(list(decoded.records),records)
        self.assertEqual(list(blocks.read(io.BytesIO(wrap([]))).records), [])

    def test_corrupt_and_short(self):
        b = wrap([pkt(1,"4b0000")])
        for index in (0,9,60,88):
            bad = bytearray(b)
            bad[index] ^= 31
            with self.assertRaises(ValueError):
                list(blocks.read(io.BytesIO(bad)).records)
        for n in (0,20,64,len(b)-1):
            with self.assertRaises(ValueError):
                blocks.read(io.BytesIO(b[:n]))

    def test_block_gap_and_order(self):
        frames = [Packet(i,i,bytes(32768)) for i in range(1,4)]
        pieces = list(blocks.blocks(Capture(7,HZ,frames)))
        self.assertEqual(len(pieces),3)
        stats = analyze(blocks.read(io.BytesIO(pieces[0]+pieces[2])))
        self.assertEqual(stats["notices"],{"gap":1})
        for b in (pieces[0],pieces[0]+pieces[0],pieces[1]+pieces[0]):
            with self.assertRaises(ValueError):
                list(blocks.read(io.BytesIO(b)).records)

    def test_legacy_wrap_and_incomplete(self):
        words = [(0x1d2,0xfffffffe),(0x200,0xffffffff),(0x15a,5),(0x600,6),(0x1c3,9)]
        blob = b"".join(struct.pack("<II",*w) for w in words)
        first,second,tail = uan1.read(io.BytesIO(blob),HS).records
        self.assertEqual(second.ticks-first.ticks,7)
        self.assertTrue(second.rx_error)
        self.assertEqual(tail.reason,"truncated")
        with self.assertRaises(ValueError):
            list(uan1.read(io.BytesIO(struct.pack("<II",0x200,0))).records)

    def test_pcapng_layout(self):
        buf = io.BytesIO()
        writer = pcapng.Writer(buf,HZ)
        writer.write(pkt(1,"4b0000"))
        raw,offset = buf.getvalue(),0
        for expected in (0x0a0d0d0a,1,6):
            kind,n = struct.unpack_from("<II",raw,offset)
            self.assertEqual(kind,expected)
            self.assertEqual(n%4,0)
            self.assertEqual(struct.unpack_from("<I",raw,offset+n-4)[0],n)
            offset += n
        self.assertEqual(offset,len(raw))


class CoreTests(unittest.TestCase):
    def test_unknown_is_not_zero(self):
        for bad in ("4b00","4b0100","00"):
            p = decode(pkt(1,bad))
            self.assertFalse(p.good)
            self.assertIsNone(p.payload)
        self.assertIsNone(decode(pkt(1,"4b0000",True)).payload)
        self.assertIsNone(decode(pkt(1,"690011")).addr)
        self.assertEqual(decode(pkt(1,"4b0000")).payload,b"")

    def test_context_boundaries(self):
        for reason in ("reset","gap","truncated","filtered","clock_loss","mark"):
            s,rows = replay([pkt(1,"690010"),Notice(2,30,reason),pkt(2,"4b0000")])
            self.assertEqual(s["rule_hits"]["in_zero"],int(reason=="mark"))
        for first in ("690011","00"):
            s,_ = replay([pkt(1,first),pkt(2,"4b0000")])
            self.assertEqual(s["rule_hits"]["in_zero"],0)
        for x in (pkt(3,"4b0000"),pkt(2,"4b0000")._replace(ticks=90000)):
            s,rows = replay([pkt(1,"690010"), x])
            self.assertIsNone(rows[-1][0].ep)
        self.assertEqual(replay([pkt(1,"690010"),pkt(3,"4b0000")])[0]["notices"],{"gap":1})

    def test_overlapping_rules(self):
        stats,rows = replay([pkt(1,"690010"),pkt(2,"4b0000"),pkt(3,"d2"),pkt(4,"4b0000")])
        self.assertEqual(rows[1][1],("zero_data","in_zero"))
        self.assertEqual(rows[2][0].token_seq,1)
        self.assertIsNone(rows[3][0].token_seq)
        self.assertEqual(stats["packets"],4)

    def test_control_and_mask(self):
        stats,rows = replay([pkt(1,"2d13b0"),pkt(2,"c3800600030000ff00d464")])
        evt=rows[1][0]
        self.assertEqual(stats["rule_hits"]["read_descriptor"],1)
        self.assertTrue(compile_rules([{"name":"r","offset":1,"bytes":"06 ?? 03"}])[0].matches(evt))
        self.assertFalse(compile_rules([{"name":"r","offset":7,"bytes":"00 ??"}])[0].matches(evt))
        for r in ({"where":{"ep":16}},{"where":{"addr":False}},{"bytes":"GG"},{"bytes":"F"},
                  {"where":{"typo":1}},{"where":{}},{"offset":-1,"bytes":"01"}):
            with self.assertRaises(ValueError):
                compile_rules([dict(r,name="bad")])

    def test_plugin_failure_isolated(self):
        def broken(_):
            raise RuntimeError("bad decoder")
        s,rows = replay([pkt(1,"d2"),pkt(2,"d2")],{"broken":broken,"ok":lambda e:"seen"})
        self.assertEqual(len(rows),2)
        self.assertIn("broken",s["plugin_errors"])
        self.assertEqual(rows[1][2],{"ok":"seen"})


@unittest.skipUnless((LAB/"cut_enum99.bin").exists() and (LAB/"z_enum98.bin").exists(),
                     "optional original board captures")
class LabTests(unittest.TestCase):
    def test_original_captures(self):
        for name in ("cut_enum99","z_enum98"):
            with (LAB/(name+".bin")).open("rb") as f:
                cap = blocks.read(io.BytesIO(b"".join(blocks.blocks(uan1.read(f,HS)))))
                stats, r = replay(cap.records,{"bot":annotate})
            decoded = [row[0] for row in r if not isinstance(row[0], Notice)]
            with (LAB/(name+".csv")).open() as f:
                ref=list(csv.DictReader(f))
            self.assertEqual(len(decoded),4998)
            self.assertEqual(len(ref),len(decoded))
            for p,old in zip(decoded,ref):
                self.assertEqual(p.packet.raw.hex(),old["raw_hex"])
                self.assertEqual(p.check,old["check"] or "NONE")
                self.assertEqual(p.pid,old["pid"].split()[0])
                self.assertEqual((p.packet.ticks*1000+30)//60,int(old["relative_ns"]))
            if name=="cut_enum99":
                self.assertEqual(stats["rule_hits"],dict(zero_data=24,in_zero=2,
                    in_non_control_zero=0,read_descriptor=10,crc_error=0,payload_signature=1))
                self.assertIn("bot",r[843][2])
                self.assertFalse(stats["notices"])
            else:
                self.assertEqual(decoded[700].check,"BAD_CRC16")
                self.assertEqual(stats["notices"],{"truncated":1})
