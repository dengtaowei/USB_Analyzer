import unittest

from sim.retention import HZ, SOF, LPM_NYET, KEEP, IdlePolicy, decisions, estimate
from usbana.model import HS, FS, Packet, Capture, Notice


def token(pid, field):
    crc = 31
    for i in range(11):
        crc = (crc >> 1) ^ (20 if (field >> i ^ crc) & 1 else 0)
    return bytes([pid]) + (field | (crc ^ 31) << 11).to_bytes(2, "little")


def lpm(seq, tick, addr=26, attr=0x141, response=b"\x96"):
    return [Packet(seq, tick, token(0xf0, addr), HS),
            Packet(seq+1, tick+20, token(0xc3, attr), HS),
            Packet(seq+2, tick+43, response, HS)]


def frames(n):
    return [Packet(i+1, i*7500, token(0xa5, (2047+i//8) % 2048), HS)
            for i in range(n)]


def check(records, policy=None):
    result = list(decisions(records, policy or IdlePolicy()))
    ordered, folded = [], []
    for part in result:
        if isinstance(part, Notice):
            ordered.append(part)
            continue
        action, group = part
        ordered.extend(group)
        if action != KEEP:
            assert len(group) == (1 if action == SOF else 3)
            folded.append((action, group[0].seq))
    assert records == ordered
    return folded


class IdleTests(unittest.TestCase):
    def test_estimate_requires_original_packets(self):
        with self.assertRaisesRegex(ValueError, "original packets"):
            estimate(Capture(7, HZ, [Notice(1, 0, "filtered")]), IdlePolicy())

    def test_learning_wrap_frame_jump_and_jitter(self):
        sample = frames(18)
        self.assertEqual(check(sample), [(SOF, s) for s in range(10, 19)])
        for bad in (sample[9]._replace(ticks=9*7500+33),
                    sample[9]._replace(raw=token(0xa5, 1)),
                    sample[9]._replace(raw=b"\xa5\x00\x00"),
                    sample[9]._replace(rx_error=True),
                    sample[9]._replace(speed=FS)):
            self.assertEqual(check(sample[:9]+[bad]), [])
        self.assertEqual(check(frames(9)+[Packet(10,67500,token(0xa5,0),HS)]), [(SOF,10)])

    def test_lpm_is_atomic_and_keyed(self):
        group = lpm(1, 0)
        self.assertEqual([p.raw.hex() for p in group], ["f01a38","c34199","96"])
        self.assertEqual(check(group + lpm(4, 200)), [(LPM_NYET,4)])
        for other in (lpm(4,200,addr=7), lpm(4,200,attr=1), lpm(4,200,attr=0),
                      lpm(4,200,response=b"\xd2"), lpm(4,200,response=b"\x1e"),
                      lpm(4,200,response=b"\x96\x00"), lpm(4,200)[:1], lpm(4,200)[:2]):
            self.assertEqual(check(group + other), [])

    def test_crc_timeout_rx_error_and_fences(self):
        group = lpm(1, 0)
        for i in range(3):
            for what in ("rx_error", "raw", "ticks"):
                more = lpm(4, 200)
                p = more[i]
                vals = {"rx_error": True, "raw": p.raw[:-1]+bytes([p.raw[-1] ^ 128]),
                        "ticks": p.ticks+15}
                more[i] = p._replace(**{what: vals[what]})
                self.assertEqual(check(group + more), [])
        missing = estimate(Capture(7,HZ,group + lpm(5,200)), IdlePolicy())
        self.assertEqual(missing["notices"], {"gap": 1})
        self.assertEqual((missing["kept"],missing["filtered"]), (6,0))
        self.assertEqual(check(group + lpm(4,HZ-10)), [])
        self.assertEqual(check(group + lpm(4,HZ)), [])
        pending = lpm(4,200)
        self.assertEqual(check(group + pending[:2]+[Notice(6,239,"gap","loss")]+pending[2:]), [])
        self.assertEqual(check(group + [Packet(4,200,b"\x96",HS)]), [])

    def test_passthrough_and_distinct_counts(self):
        records = frames(10)+lpm(11,76000)+lpm(14,78000)
        self.assertEqual(check(records, IdlePolicy(False,False)), [])
        self.assertEqual(check(records, IdlePolicy(True,False)), [(SOF,10)])
        stats = estimate(Capture(7,HZ,records), IdlePolicy())
        self.assertEqual((stats["observed"],stats["filtered"],stats["kept"]),(16,4,12))
        self.assertEqual(stats["filtered_spans"],2)
        with self.assertRaises(ValueError):
            estimate(Capture(7,48000000,records), IdlePolicy())
