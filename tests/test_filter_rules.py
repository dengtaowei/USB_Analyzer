import io
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from sim.filter import data, token, rule_vectors
from usbana.io import blocks, live
from usbana.hardware import encode, effects, PRESETS
from usbana.model import Capture, HS, Notice, Packet
from usbana.pipeline import analyze


class Link:
    def __init__(self, raw, caps=16):
        self.buf = io.BytesIO(live.REPLY.pack(b"CAP2", 0, caps) +
                              live.REPLY.pack(b"BLK2", 0, len(raw)) + raw)
        self.sent = []

    def write(self, payload):
        self.sent.append(payload)

    def read(self, size):
        return self.buf.read(min(size, 13))


class FilterRules(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.spec = json.loads(Path("examples/setup-trigger.json").read_text())
        self.bank = encode(self.spec)
        self.rows = [Notice(1, 10, "mark", "TRIG#1"),
                     Packet(1, 10, token(0x2d, addr=0, ep=0), HS),
                     Packet(2, 42, data(bytes.fromhex("80 06 00 01 00 00 12 00")), HS)]
        self.archive = b"".join(blocks.blocks(Capture(1, 60000000, self.rows, 2)))
        self.bad = [{"steps":[dict(event="setup",min_payload=9)]},
                    {"steps":[dict(event="setup",max_payload=7)]},
                    {"steps":[dict(event="nak"),dict(event="setup",min_payload=9)]},
                    {"rules":[]}, {"rules":[{}]}, {"rules":[{"action":"drop"}]},
                    {"rules":[{"action":"slice","endpoints":[0]}]},
                    {"rules":[{"action":"slice","endpoints":[1],"min_payload":63}]},
                    {"rules":[{"action":"keep","direction":"setup","offset":7,"mask":256}]},
                    {"rules":[{"action":"trigger","endpoints":[1],"mask":1,"value":2}]},
                    {"rules":[{"action":"keep","endpoints":[1]}],"post_ms":0},
                    {"rules":[{"action":"keep","endpoints":[1]}]*5},
                    {"rules":[{"action":"keep","endpoints":[1],"offset":True}]},
                    {"rules":[{"action":"trigger","endpoints":[1],"mask":2**32}]},
                    {"rules":[{"action":"trigger","direction":"in","endpoints":[1],"pids":["ACK"]}]}]

    def test_layout(self):
        self.assertEqual(self.bank.hex(), "04000000e8030000010000e20840000080060000ffff0000"+"00"*48)
        bank = encode(rule_vectors()[0])
        self.assertEqual(len(bank), 72)
        self.assertEqual(effects(bank).triggers, 2)
        self.assertTrue(effects(bank).sliced)
        for spec in self.bad:
            with self.subTest(spec=spec), self.assertRaises(ValueError):
                encode(spec)
        for bad in (bytes(72), self.bank[:-1], self.bank[:-1]+bytes([1])):
            with self.assertRaises(ValueError):
                effects(bad)

    def test_trigger_accounting(self):
        path = self.root/"a.uba"
        link = Link(self.archive)
        result = live.record(link, path, 1, 1500, bank=self.bank)
        self.assertEqual(link.sent[1], live.REQUEST.pack(b"FILT", 1500, 1)+self.bank)
        self.assertEqual(result["trigger"], {"seq":1, "rule":1, "ticks":10})
        report = analyze(blocks.read(io.BytesIO(path.read_bytes())))
        self.assertEqual(result["trigger"], report["trigger"])
        self.assertEqual(result["accounted_packets"], 2)
        self.assertEqual(report["notices"], {"mark":1})

    def test_reject_wrong_mark_and_old_firmware(self):
        old = Link(self.archive, 7)
        with self.assertRaisesRegex(ValueError, "FILTER"):
            live.record(old, self.root/"old.uba", 1, 1000, bank=self.bank)
        self.assertEqual(len(old.sent), 1)
        with self.assertRaisesRegex(ValueError, "trigger"):
            live.record(Link(self.archive), self.root/"bad.uba", 1, 1000,
                        bank=encode({"rules":[{"action":"keep","endpoints":[1]}]}))
        for rows in (self.rows[:1], self.rows[:1]+self.rows, [self.rows[0]._replace(ticks=11)]+self.rows[1:]):
            with self.assertRaisesRegex(ValueError, "trigger"):
                analyze(Capture(1,60000000,rows,2))

    @unittest.skipUnless(os.environ.get("USB_SCOPE_EXE"), "set USB_SCOPE_EXE")
    def test_qt_contract(self):
        trace = self.root/"run.uba"
        trace.write_bytes(self.archive)
        policy = self.root/"policy.json"
        specs = [self.spec, rule_vectors()[0], json.loads(Path("examples/trigger.json").read_text())]
        specs.extend(PRESETS.values())
        specs.extend([{"steps":[dict(event="setup",min_payload=8,max_payload=8)]},
                      {"steps":[dict(event="setup",min_payload=7,max_payload=9)]},
                      {"steps":[dict(event="data",min_payload=9)]},
                      {"stats_ms":10,"monitor":dict(address=127,endpoint=15,direction="in",period_uf=1023)},
                      {"steps":[dict(event="gpio",actions=["trigger","mark","pulse"])],
                       "gpio":dict(input="falling",output="low",width_ticks=4294967295)},
                      {"steps":[dict(event="retry",address=7,endpoint=1,direction="in",timeout_ticks=1,
                                     on_timeout=["mark"],actions=["trigger"],times=65535)]}])
        for i,spec in enumerate(specs+self.bad):
            with self.subTest(spec=spec):
                policy.write_text(json.dumps(spec))
                report = self.root/("%d.json" % i)
                r = subprocess.run([os.environ["USB_SCOPE_EXE"], "--inspect", str(trace),
                                    "--json", str(report), "--hardware", str(policy),
                                    "--filter", "trigger"], timeout=10)
                got = json.loads(report.read_text(encoding="utf8"))
                if i >= len(specs):
                    self.assertNotEqual(r.returncode,0)
                    self.assertIn("error",got)
                    continue
                self.assertEqual(r.returncode,0,got.get("error"))
                self.assertEqual(got["hardware"],encode(spec).hex())
                self.assertEqual((got["triggerRule"],got["triggerSeq"],got["matches"]),(1,1,1))
