"""Run against a local Qt build. No USB device, GUI, or system input required."""
from pathlib import Path
import json
import os
import struct
import subprocess
import tempfile
import unittest

from usbana.io.blocks import blocks
from usbana.model import Capture, FilteredSpan, HS, Notice, Packet

EXE = Path(os.environ.get("USB_SCOPE_EXE", Path(__file__).resolve().parents[1] / "build/qt/UsbScope/UsbScope.exe"))


@unittest.skipUnless(EXE.exists(), "build desktop/UsbScope.pro and deploy Qt first")
class DesktopTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)
        self.path = self.folder/"sample.uba"
        self.pcap = self.folder/"export.pcapng"
        self.rows = [
            Packet(1, 10, bytes.fromhex("2d0010"), HS),
            Packet(2, 30, bytes.fromhex("c38006000100004000dd94"), HS),
            Packet(3, 60, b"\xd2", HS),
            Packet(4, 70, bytes.fromhex("a59ecb"), HS),
            Notice(5, 100, "filtered", FilteredSpan(8, 180, 10, 1, 1, 1, 3)),
            Notice(9, 181, "gap", "fifo lost 2 packets"),
            Packet(11, 220, b"\xd2", HS, True)]
        self.data = b"".join(blocks(Capture(123, 60000000, self.rows, 2)))
        self.path.write_bytes(self.data)

    def inspect(self, *args, error=False):
        report = self.folder/"result.json"
        subprocess.run([str(EXE), "--inspect", str(self.path), "--json", str(report), *args],
                       check=not error, timeout=10)
        result = json.loads(report.read_text(encoding="utf-8"))
        self.assertEqual("error" in result, error, result)
        return result

    def test_counts_and_default_hide_sof(self):
        r = self.inspect()
        self.assertEqual([r[k] for k in ("packets","filtered","lost","total","errors","matches")],
                         [5,4,2,11,1,4])

    def test_control_payload_and_usbll(self):
        r = self.inspect("--filter", "token=SETUP data=80:06:??:01 len>=8", "--export", str(self.pcap))
        self.assertEqual(r["matches"], 1)
        p = self.pcap.read_bytes()
        self.assertEqual(struct.unpack_from("<H", p, 36)[0], 288)
        self.assertEqual(struct.unpack_from("<I", p, 60)[0], 6)
        self.assertEqual(p[88:99], self.rows[1].raw)

    def test_match_or_and_ranges(self):
        r = self.inspect("--filter", "pid=ACK|DATA0 seq>=3 seq<11")
        self.assertEqual(r["matches"], 1)

    def test_invalid_expression(self):
        self.inspect("--filter", "ep=16", error=True)

    def test_bad_crc32(self):
        self.path.write_bytes(self.data[:-1] + b"\x01")
        self.assertIn("CRC32", self.inspect(error=True)["error"])

    def test_incomplete_block(self):
        self.path.write_bytes(self.data[:-1])
        self.inspect(error=True)
