"""Offline probe analysis with synthetic control tokens only."""
import unittest

from sim.fsprobe.report import TRIGGER, inspect
from sim.fsprobe.sync_check import compare_sof, probe, sof_symbols, token
from usbana.model import Capture, FS, HS, Notice, Packet


class ProbeTests(unittest.TestCase):
    def test_round_trip_all_sofs(self):
        for frame in range(2048):
            _, states = sof_symbols(frame)
            data = token(states)
            self.assertEqual(frame, int.from_bytes(data[2:], 'little') & 2047)
        self.assertEqual(token(sof_symbols(799)[1]), bytes.fromhex("80 A5 1F 83"))

    def test_reject_invalid_tokens(self):
        levels = sof_symbols(799)[1]
        for bad in (levels[:-1], levels[:4]+"S"+levels[5:], "K"*32,
                    levels[:-1]+"K", levels[1:]):
            with self.assertRaises(ValueError):
                token(bad)

    def test_state_only_and_two_phases(self):
        _, states = sof_symbols(1088)
        # Update the state in RXCMD only on transitions, with no NXT data.
        words = [0] * (TRIGGER + 1)
        prev = "J"
        for level in states + "S":
            sample = 512 | "SJK".index(level)
            words.extend(([512, sample | (sample << 10), 0, 0, 0]
                          if prev != level else [0] * 5))
            words[-5] |= words[-5] << 10
            prev = level
        self.assertFalse(inspect(words)[0])
        for shift in (0, 10):
            self.assertEqual(probe(words, 0, 170, shift)[2], bytes.fromhex("80 A5 40 EC"))
        with self.assertRaises(ValueError):
            probe(words, 0, 150)

    def test_host_disconnect(self):
        words = [512, 0x369, 0x221, 0x313, 0x399, 0x201, 0]
        self.assertEqual(len(inspect(words)[0]), 1)
        self.assertEqual(len(inspect(words, hold=False)[0]), 2)

    def test_isolated_gap(self):
        a = Packet(1, 0, bytes.fromhex("A5 3F D4"), FS)
        b = Packet(2, 60080, b"\xd8", FS)
        c = Packet(3, 120000, bytes.fromhex("A5 41 14"), FS)

        def compare(*rows):
            return compare_sof(Capture(1, 60000000, rows, speed=FS))

        stats = compare(a, b, c)
        self.assertEqual((stats["matched"], stats["bits"], stats["mismatch"]), (1, 8, 0))
        self.assertEqual(compare(a, b._replace(raw=b"\xd9"), c)["mismatch"], 1)
        self.assertEqual(compare(a, b, b, c)["ambiguous"], 1)
        self.assertEqual(compare(a, b._replace(ticks=60200), c)["silent_pattern"], 1)
        self.assertFalse(compare(a, Notice(2, 1, "gap"), c))
        with self.assertRaises(ValueError):
            compare_sof(Capture(1, 60000000, (), speed=HS))
