"""Test third-party decoders and transport through public CLI entry points."""
import json
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

from usbana import extensions
from usbana.io import blocks, live
from usbana.model import Packet, Capture, Notice, HS
from usbana.pipeline import analyze


class ExtensionTests(unittest.TestCase):
    def test_cli_external_link_and_stateful_decoder(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            # Neither the synthetic backend nor the parser is in usbana.
            (root / "demo_ext.py").write_text("""
import io
from contextlib import contextmanager
from usbana.io import blocks
from usbana.io.transport import REQUEST, REPLY
from usbana.model import Capture, Packet, HS

class Link:
    def write(self, data):
        tag, ms, run = REQUEST.unpack(data)
        assert tag == b'REC1' and run == 42
        packets = [Packet(i, i*64, bytes([0xd2]), HS) for i in range(1, 4)]
        raw = next(blocks.blocks(Capture(run, 60000000, packets)))
        self.wire = io.BytesIO(REPLY.pack(b'BLK1', 0, len(raw)) + raw)
        return len(data)
    def read(self, size):
        return self.wire.read(min(size, 5))

@contextmanager
def connect():
    yield Link()

class Decoder:
    def __init__(self, ctx):
        self.run = ctx.run
        self.count = 0
    def __call__(self, event):
        self.count += 1
        return {'number':self.count, 'pid':event.pid}
    def summary(self):
        return {'run':self.run, 'count':self.count}

def broken(ctx):
    raise ValueError("init failed")
""", encoding="utf-8")
            env = dict(os.environ, PYTHONPATH=tmp + os.pathsep + os.environ.get("PYTHONPATH",""))
            archive = str(root / "demo.uba")
            options = ["--plugin", "demo_ext:Decoder", "--plugin", "demo_ext:broken"]
            cli = [sys.executable, "-m", "usbana"]
            subprocess.run(cli+["record", archive, "--run", "42", "--ms", "100",
                           "--backend", "demo_ext:connect", "--out", str(root/"live")]+options,
                           check=True, env=env, stdout=subprocess.PIPE)
            subprocess.run(cli+["replay", archive, "--out", str(root/"replay")]+options,
                           check=True, env=env, stdout=subprocess.PIPE)
            def report(subdir):
                return json.loads((root/subdir/"summary.json").read_text())
            result = report("live")
            self.assertEqual(result, report("replay"))
            self.assertEqual(result["plugin_summaries"]["demo_ext:Decoder"], {"run":42, "count":3})
            self.assertIn("init failed", result["plugin_errors"]["demo_ext:broken"])
            for folder, name in [("live","hits.jsonl"), ("replay","events.jsonl")]:
                rows = (root/folder/name).read_text().splitlines()
                self.assertEqual([json.loads(r)["annotations"]["demo_ext:Decoder"]["number"]
                                  for r in rows], [1,2,3])

    def test_bad_decoder_does_not_poison_report(self):
        def invalid(event):
            return {"bad":float("nan")}
        s = analyze(Capture(11, 60000000, [Packet(1,4,b"\xd2",HS)]), plugins={"bad":invalid})
        self.assertIn("bad", s["plugin_errors"])
        for spec in (["bot", "bot"], ["missing"], ["..bad:path"], ["sys:version"]):
            with self.assertRaises(ValueError):
                extensions.factories(spec)

    def test_short_control_write_never_reaches_read(self):
        class Broken:
            def write(self, data):
                return len(data)-1
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)/"bad.uba"
            with self.assertRaisesRegex(OSError, "short request"):
                live.record(Broken(), out, 1, 100)
            self.assertFalse(out.exists())

    def test_declared_gap_must_start_at_next_seq(self):
        with self.assertRaisesRegex(ValueError,"out of sequence"):
            analyze(Capture(1, 60000000, [Notice(5,0,"gap","fifo lost 1 packets")]))
