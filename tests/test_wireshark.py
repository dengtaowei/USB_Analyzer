from usbana.hardware import PRESETS, encode
"""Exercise the live pipe without requiring hardware or Wireshark."""
import io
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

from usbana.io import blocks, live, pcapng
from usbana.model import Capture, HS, Notice, Packet, FilteredSpan
from usbana.wireshark import Wireshark, forward


class Viewer(unittest.TestCase):
    def setUp(self):
        self.rows = [
            Packet(1, 10, b"\xa5\x00\x10", HS),
            Packet(2, 20, b"\xd2", HS),
            Notice(3, 30, "filtered", FilteredSpan(4, 40, 6, 2, 0, 1, 1)),
            Packet(5, 50, b"\xc3\xa5\x00\x00", HS),
            Packet(6, 60, b"\x05", HS, True),
        ]
        self.capture = Capture(5, 60000000, self.rows, 2)

    def expected(self, include_sof=False):
        data = io.BytesIO()
        writer = pcapng.Writer(data, self.capture.hz)
        for i in ([0, 1, 3, 4] if include_sof else [1, 3, 4]):
            writer.write(self.rows[i])
        return data.getvalue()

    def test_pid_only_and_optional_sof(self):
        for include in (False, True):
            data = io.BytesIO()
            info = forward(self.capture, pcapng.Writer(data, self.capture.hz), include)
            self.assertEqual(data.getvalue(), self.expected(include))
            self.assertEqual(info, dict(sent=3+include, sof_skipped=int(not include)))

    def test_real_pipe_before_last_and_unchanged_archive(self):
        # The consumer copies the PCAPNG stream, including the initial headers.
        script = """
import sys
src = sys.stdin.buffer if sys.argv[2] == '-' else open(sys.argv[2], 'rb')
with open(sys.argv[1], 'xb', buffering=0) as out:
    for chunk in iter(lambda: src.read1(8192), b''):
        out.write(chunk)
"""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            dest, view = root/"live.uba", root/"view.pcapng"
            observer = Wireshark(command=[sys.executable, "-c", script, str(view)])
            # Split naturally into blocks so the first batch is visible while
            # the producer is still running, before a LAST has been supplied.
            extra = [Packet(i, 70+i, b"\x5a", HS) for i in range(7, 2100)]
            encoded = list(blocks.blocks(self.capture._replace(records=self.rows + extra)))
            self.assertGreater(len(encoded), 1)
            reply = live.REPLY.pack
            wire = io.BytesIO(reply(b"CAP2", 0, 16) + b"".join(
                reply(b"BLK2", 0, len(b))+b for b in encoded))
            boundary = live.REPLY.size*2 + len(encoded[0])
            def read(n):
                if wire.tell() == boundary:
                    for _ in range(250):
                        if view.exists() and view.read_bytes().startswith(self.expected()):
                            break
                        time.sleep(0.02)
                    self.assertTrue(view.read_bytes().startswith(self.expected()))
                return wire.read(n)
            link = type("Link", (), {"write": staticmethod(lambda b: len(b)),
                                     "read": staticmethod(read)})()
            stats = live.record(link, dest, 5, 500, observer=observer, profile="filter", bank=encode(PRESETS["idle"]))
            self.assertEqual(dest.read_bytes(), b"".join(encoded))
            self.assertEqual(observer.result, {"sent": 3+len(extra), "sof_skipped": 1})
            self.assertEqual(stats["packets"], len(extra)+4)
            self.assertEqual(stats["filtered_packets"], 2)

    def test_include_flag_requires_viewer(self):
        result = subprocess.run([sys.executable, "-m", "usbana", "record", "unused.uba",
                                 "--run", "1", "--include-sof"],
                                stderr=subprocess.PIPE)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(b"--include-sof requires --wireshark", result.stderr)
