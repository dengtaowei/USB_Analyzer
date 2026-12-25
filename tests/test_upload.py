"""Host framing tests also run on systems without winusb.dll."""
import hashlib
import io

import tempfile
import unittest
from pathlib import Path

from usbana.io import blocks, upload
from usbana.model import Capture, Packet, HS


class Loop:
    def __init__(self, data, header=None):
        self.stream = io.BytesIO((header or upload.REPLY.pack(b"UPL1", 0, len(data))) + data)
        self.requests = []

    def read(self, size):
        return self.stream.read(min(size, 147))

    def write(self, data):
        self.requests.append(data)


class UploadTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.target = Path(self.temp.name) / "sample.uba"
        self.data = b"".join(blocks.blocks(Capture(19, 60000000, (
            Packet(i, i * 100, b"x" * 1000, HS) for i in range(1, 148)))))

    def test_fragmented_multiple_blocks(self):
        link = Loop(self.data)
        stats = upload.receive(link, self.target)
        self.assertEqual(stats["sha256"], hashlib.sha256(self.data).hexdigest())
        self.assertEqual(stats["packets"], 147)
        self.assertEqual(stats["gaps"], 0)
        self.assertEqual(self.target.read_bytes(), self.data)
        self.assertEqual(link.requests, [b"GET1"])
        with self.assertRaises(FileExistsError):
            upload.receive(link, self.target)
        self.assertEqual(link.requests, [b"GET1"])

    def test_reject_invalid_transfers(self):
        cases = [Loop(self.data[:72], upload.REPLY.pack(b"UPL1", 0, len(self.data))),
                 Loop(self.data + bytes(8)),
                 Loop(b"", upload.REPLY.pack(b"UPL1", 5, 0)),
                 Loop(b"", upload.REPLY.pack(b"UPL1", 0, 1 << 32)),
                 Loop(b"", upload.REPLY.pack(b"FAIL", 0, 64)),
                 Loop(self.data[:-1] + bytes([self.data[-1] ^ 1]))]
        for link in cases:
            with self.assertRaises(ValueError):
                upload.receive(link, self.target)
            self.assertEqual(list(self.target.parent.iterdir()), [])

    def test_no_overwrite_partial(self):
        p = self.target.with_name(self.target.name + ".partial")
        p.write_bytes(b"existing")
        with self.assertRaises(FileExistsError):
            upload.receive(Loop(self.data), self.target)
        self.assertEqual(p.read_bytes(), b"existing")
        self.assertFalse(self.target.exists())

    def test_wrong_snapshot(self):
        with self.assertRaisesRegex(ValueError, "expected run 20, received run 19"):
            upload.receive(Loop(self.data), self.target, expected_run=20)
        self.assertEqual(list(self.target.parent.iterdir()), [])
