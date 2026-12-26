"""Wire, archive and rearm contract for the hardware event program."""
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from usbana.core.trigger import TriggerTracker
from usbana.hardware import PRESETS, effects, encode
from usbana.io import live, blocks, series
from usbana.io.commands import plan
from usbana.model import Capture, Notice, Packet, HS
from usbana.pipeline import analyze


class WatchContract(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.traffic = encode(PRESETS["traffic"])

    def test_wire(self):
        base = encode(PRESETS["poll"])
        self.assertEqual(len(plan(1, 100, bank=base).request), 88)
        bank = encode(PRESETS["capture"])
        request = plan(2, 200, bank=bank)
        self.assertEqual(request.capability, 0x30)
        self.assertEqual(len(request.request), 280)
        self.assertEqual(request.request[:4], b"FILT")
        self.assertTrue(request.effects.watch)
        self.assertEqual(bank[88], 22|64)
        self.assertEqual(bank[116:124], bytes.fromhex("80060000ffff0000"))

    def test_reject_invalid_conditions(self):
        bad = [dict(event="setup",windows=[dict(offset=7,mask=256)]),
               dict(event="data",combine="any",windows=[dict(mask=1)]),
               dict(event="ack",direction="up"),dict(event="retry",endpoint=1),
               dict(event="toggle",address=1,direction="in",endpoint=0),
               dict(event="nak",times=0),dict(event="sof",endpoint=1),
               dict(event="gpio"),dict(event="silence"),dict(event="error",next=2),
               dict(event="ack",actions=["pulse"]),dict(event="ack",on_timeout=["mark"])]
        for item in bad:
            with self.subTest(step=item), self.assertRaises(ValueError):
                encode(dict(steps=[item]))
        for policy in [dict(steps=[dict(event="ack")]*5),dict(stats_ms=1),dict(stats_only=True),
                       dict(pre_ms=0,sof=True),dict(stats_ms=10,monitor={}),
                       dict(stats_ms=10,pre_ms=20,steps=[dict(event="packet")]),
                       dict(steps=[dict(event="error")],rules=[dict(action="trigger",direction="setup")])]:
            with self.subTest(policy=policy), self.assertRaises(ValueError):
                encode(policy)
        for offset,value in [(88,0),(92,0),(112,8),(88,73)]:
            raw = bytearray(encode(PRESETS["capture"]))
            raw[offset] = value
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                effects(bytes(raw))

    def test_archive(self):
        rows = [Notice(1,20,"mark","WINDOW 11 20 0 20"), Packet(1,20,b"\xd2",HS),
                Notice(2,20,"mark","WATCH 265 20 1"),Notice(2,20,"mark","NOTE 9 20 1"),
                Notice(2,20,"mark","COUNTS 7 1 1 0 0 12")]
        report = analyze(Capture(8,60000000,rows,2))
        self.assertEqual(report["trigger"], dict(step=2,event="ack",seq=1,ticks=20,timeout=False))
        self.assertEqual(report["note"]["step"], 1)
        self.assertEqual(report["window"]["skipped"], 11)
        self.assertEqual(report["watch_counts"]["hits"], [1,1,0,0])
        for text in ("WATCH 31 1 0","WATCH 1 1 1","STAT 4","WINDOW 1 2 3 4","NOTE 2 3 -1"):
            with self.subTest(text=text), self.assertRaises(ValueError):
                TriggerTracker(2).feed(Notice(1,0,"mark",text),1,None)

    def test_timeout_and_stats(self):
        stat = "STAT 2183 4 10 1 0 0 0 0 0" + " 0"*12 + " 1 0 0 2"
        marks = ("RECFG 5 19 0",stat,"OMIT 4 1000","WATCH 1039 1000 0","COUNTS 5 0 0 0 0 19")
        rows = [Notice(1,1000,"mark",s) for s in marks]
        archive = b"".join(blocks.blocks(Capture(3,60000000,rows,2)))
        report = analyze(blocks.read(io.BytesIO(archive)))
        self.assertEqual(report["accounted_packets"],4)
        self.assertEqual((report["packets"],report["dropped_packets"]),(0,0))
        self.assertTrue(report["trigger"]["timeout"])
        self.assertEqual(report["trigger"]["seq"],0)
        self.assertEqual(report["last_update"]["applied_tick"],19)
        self.assertEqual(report["monitor"]["missed_periods"],2)
        exe = os.environ.get("USB_SCOPE_EXE")
        if exe:
            trace,output = self.root/"q.uba",self.root/"q.json"
            trace.write_bytes(archive)
            subprocess.run([exe,"--inspect",str(trace),"--json",str(output)],check=True,timeout=10)
            got=json.loads(output.read_text(encoding="utf8"))
            self.assertEqual((got["statsRows"],got["statsPackets"],got["triggerSeq"]),(1,4,0))

    def test_reload_program_only(self):
        path=self.root/"policy.json"
        initial=encode(dict(steps=[dict(event="ack")]))
        read=series.reload_policy(path,initial)
        path.write_text(json.dumps(PRESETS["traffic"]))
        with self.assertWarns(UserWarning):
            self.assertIsNone(read())
        spec=dict(steps=[dict(event="crc16")])
        path.write_text(json.dumps(spec))
        self.assertEqual(read(),encode(spec))
        self.assertIsNone(read())

    def test_segment_manifest(self):
        def record(link,name,run,ms,**kwargs):
            name.write_bytes(b"test")
            return dict(run=run)
        target=self.root/"a.uba"
        with patch.object(series,"record",side_effect=record):
            result=series.record_series(None,target,100,300,3,bank=self.traffic)
            entries=[json.loads(l) for l in Path(result["manifest"]).read_text().splitlines()]
            self.assertEqual([r["run"] for r in entries],[100,101,102])
            self.assertIsNone(entries[0]["rearm_s"])
            self.assertGreaterEqual(entries[1]["rearm_s"],0)
            with self.assertRaises(ValueError):
                series.record_series(None,target,10,200,3,bank=self.traffic)
