"""A direct FS link uses the same capture and archive paths as HS."""
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from sim.filter import token, data
from usbana.contract import CAP_FILTER, CAP_FS, START_FS_BIT
from usbana.core.usb import TokenTracker
from usbana.hardware import encode
from usbana.io import blocks, live
from usbana.io.commands import plan
from usbana.io.transport import REPLY, REQUEST
from usbana.model import Packet, Capture, HS, FS


class Link:
    def __init__(self, blob, caps=CAP_FILTER | CAP_FS, tag=b"BLK2"):
        self.read = io.BytesIO(REPLY.pack(b"CAP2", 0, caps) +
                               REPLY.pack(tag, 0, len(blob)) + blob).read
        self.commands = []

    def write(self, b):
        self.commands.append(b)
        return len(b)


class DualSpeed(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name)/"fs.uba"

    def inspect(self, blob, name):
        exe = os.environ.get("USB_SCOPE_EXE")
        if not exe:
            self.skipTest("set USB_SCOPE_EXE to cross-check Qt")
        source = self.path.with_name(name+".uba")
        source.write_bytes(blob)
        report = source.with_suffix(".json")
        subprocess.check_call([exe,"--inspect",str(source),"--json",str(report),
                               "--filter","req=get_descriptor"],timeout=10)
        return json.loads(report.read_text(encoding="utf-8"))

    @staticmethod
    def block(rows, rate=FS, version=2):
        return b"".join(blocks.blocks(Capture(17,60000000,rows,version,rate)))

    def test_select_speed_independently(self):
        for profile,tag in (("raw",b"REC1"),("filter",b"FILT")):
            hs = plan(17,500,profile=profile)
            fs = plan(17,500,profile=profile,speed="fs")
            self.assertEqual(fs.request[16:], hs.request[16:])
            self.assertEqual(REQUEST.unpack(fs.request[:16]),(tag,500|(1<<START_FS_BIT),17))
            link = Link(b"",caps=CAP_FILTER)
            with self.assertRaisesRegex(ValueError,"FS"):
                fs.negotiate(link)
            self.assertEqual(len(link.commands),1)
        with self.assertRaises(ValueError):
            plan(17,500,speed="ls")
        with self.assertRaises(ValueError):
            plan(17,500,speed="fs",test=True)

    def test_live_fs_pairs(self):
        for dt in (150,200,255):
            rows = [Packet(1,500,token(0x69,11,5),FS),
                    Packet(2,500+dt,b"\x5a",FS,packed_nak=True)]
            link=Link(self.block(rows))
            path=self.path.with_name(str(dt)+".uba")
            result=live.record(link,path,17,500,profile="filter",speed="fs")
            self.assertEqual((result["speed"],result["packed_nak_pairs"]),("fs",1))
            with path.open("rb") as f:
                trace=blocks.read(f)
                self.assertEqual(trace.speed,FS)
                self.assertEqual(list(trace.records),rows)

    def test_live_wrong_speed_even_without_packets(self):
        for rate in (0,HS):
            with self.assertRaises(ValueError):
                live.record(Link(self.block([],rate,1),tag=b"BLK1"),
                            self.path.with_name(str(rate)+".uba"),17,500,speed="fs")

    def test_guard_archive_timing(self):
        for dt in (20,149,256):
            rows=[Packet(1,10,token(0x69,3,1),FS),Packet(2,10+dt,b"\x5a",FS,packed_nak=True)]
            with self.assertRaises(ValueError):
                self.block(rows)
        with self.assertRaises(ValueError):
            self.block([Packet(1,10,b"\xd2",HS)])
        with self.assertRaises(ValueError):
            plan(17,500,bank=encode({"stats_ms":20,"monitor":{"address":3,
                 "endpoint":4,"direction":"in","period_uf":1}}),speed="fs")

    def test_frontend_audit_distinguishes_corruption_from_dma_loss(self):
        from sim.link_audit import audit
        rows=[Packet(1,10,token(0xa5,0,0),FS),
              Packet(2,230,b"\xf8",FS),Packet(3,340,b"\x5a",FS),
              Packet(4,120010,token(0xa5,2,0),FS),
              Packet(5,120260,token(0x69,31,2),FS),
              Packet(6,120450,b"\x5a",FS,packed_nak=True)]
        summary=audit(blocks.read(io.BytesIO(self.block(rows))))
        self.assertEqual(summary["counts"],dict(packets=6,invalid=1,packed_nak=1,
             nak_without_confirmed_token=1,sof_number_anomalies=1,sof_period_anomalies=1))

    def test_fs_control_and_qt(self):
        # Generic SETUP, descriptor request, ACK, interleaved bulk/interrupt polling.
        rows=[Packet(1,40,token(0x2d,0,0),FS),
              Packet(2,240,data(bytes.fromhex("8006000100001200")),FS),
              Packet(3,760,b"\xd2",FS),Packet(4,1160,token(0x69,6,3),FS),
              Packet(5,1360,b"\x5a",FS,packed_nak=True)]
        tracker=TokenTracker(60000000)
        dec=[tracker.feed(p) for p in rows]
        self.assertEqual([p.token_seq for p in dec],[1,1,1,4,4])
        self.assertFalse(dec[1].inferred or dec[4].inferred)
        report=self.inspect(self.block(rows),"control")
        self.assertEqual((report["speed"],report["matches"],report["packedNak"]),("fs",1,1))
        self.assertEqual(self.inspect(self.block([]),"empty")["speed"],"fs")
