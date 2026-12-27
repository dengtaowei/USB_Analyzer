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

if __package__:
    from .test_iso import Wire, data, token
else:
    from test_iso import Wire, data, token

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

    def test_summary_not_a_capture_gap(self):
        from usbana.model import PollSummary
        row = PollSummary(135, 2, 10, 100, 90, 90)
        notice = Notice(1, 10, "filtered", FilteredSpan(4, 130, 8, 0, 0, 1, 4, (row,)))
        self.path.write_bytes(b"".join(blocks(Capture(1, 60000000, [notice], 2, HS))))
        result = self.inspect("--query", "poll.count >= 2 && ep == 1 && poll.duration > 1us")
        self.assertEqual(result["query"]["count"], 1)
        self.assertEqual(result["query"]["rows"][0]["nakCount"], 2)
        self.assertEqual((result["summarizedNak"], result["packets"], result["total"]), (2,0,4))
        self.assertEqual(result["traffic"]["summarizedNak"], 2)
        self.assertEqual(result["traffic"]["gaps"], 0)

    def test_preview_rule_order_and_ep0(self):
        rows = self.rows[:3]
        for body in (b"\x80\x06"+bytes(62), bytes(64)):
            t = len(rows)*100
            rows += [Packet(len(rows)+1, t, token(0x69, 7 | 128), HS),
                     Packet(len(rows)+2, t+30, data(0xc3, body), HS)]
        spec = self.folder/"policy.json"
        spec.write_text(json.dumps({"rules":[
            dict(action="trigger", direction="setup", mask=65535, value=0x0680),
            dict(action="keep", endpoints=[1], mask=65535, value=0x0680),
            dict(action="slice", endpoints=[1])]}), encoding="utf-8")
        self.path.write_bytes(b"".join(blocks(Capture(1, 60000000, rows, 1, HS))))
        result = self.inspect("--hardware", str(spec), "--preview-policy")
        self.assertEqual(result["preview"]["ruleHits"], [1, 1, 1, 0])
        self.assertEqual(result["preview"]["sliced"], 1)

    def test_preview_respects_continuity_and_annotations(self):
        spec = self.folder/"policy.json"
        spec.write_text(json.dumps({"in_nak": True, "nak_summary_ms": 10}), encoding="utf-8")
        for reason in ("gap", "clock_loss", "truncated", "reset", "mark"):
            with self.subTest(reason=reason):
                rows = [Packet(1, 100, token(0x69, 7 | 128), HS),
                        Notice(2, 110, reason, "annotation"),
                        Packet(2, 132, bytes([0x5a]), HS)]
                self.path.write_bytes(b"".join(blocks(Capture(1, 60000000, rows, 1, HS))))
                r = self.inspect("--hardware", str(spec), "--preview-policy")["preview"]
                (self.folder/"result.json").unlink()
                self.assertEqual(r["packedPairs"], int(reason == "mark"))
                self.assertEqual(r["estimatedBytes"], 32 if reason == "mark" else 64)

    def test_preview_breaks_summary_on_bus_reset(self):
        spec = self.folder/"policy.json"
        spec.write_text('{"in_nak":true,"nak_summary_ms":100}', encoding="utf-8")
        rows = [Packet(1, 100, token(0x69, 7 | 128), HS), Packet(2, 132, bytes([0x5a]), HS),
                Notice(3, 145, "mark", "BUS 1 140 145 1"), Notice(3, 150, "mark", "BUS 1 140 150 0"),
                Packet(3, 200, token(0x69, 7 | 128), HS), Packet(4, 232, bytes([0x5a]), HS)]
        self.path.write_bytes(b"".join(blocks(Capture(1, 60000000, rows, 1, HS))))
        r = self.inspect("--hardware", str(spec), "--preview-policy")["preview"]
        self.assertEqual((r["packedPairs"], r["summaryPairs"]), (2, 0))

    def test_preview_interleaved_polls(self):
        from usbana.hardware import PRESETS, encode
        rows = []
        for i in range(12):
            rows.append(Packet(i*2+1, i*300, token(0x69, 7 | (1+i%3)<<7), HS))
            rows.append(Packet(i*2+2, i*300+32, b"\x5a", HS))
        self.path.write_bytes(b"".join(blocks(Capture(1, 60000000, rows, 1, HS))))
        spec = self.folder/"policy.json"
        spec.write_text(json.dumps(PRESETS["smart"]), encoding="utf-8")
        r = self.inspect("--hardware", str(spec), "--preview-policy")
        self.assertEqual(r["hardware"], encode(PRESETS["smart"]).hex())
        self.assertEqual(r["preview"]["summaryPairs"], 12)
        self.assertEqual(r["preview"]["estimatedBytes"], 160)

    def test_counts_and_default_hide_sof(self):
        r = self.inspect()
        self.assertEqual([r[k] for k in ("packets","filtered","lost","total","errors","matches")],
                         [5,4,2,11,1,4])

    def test_hide_nak_transactions(self):
        raw = "6983e0 5a b483e0 5a e183e0 c3616263b6a8 5a e183e0 c3616263b6a8 d2 6983e0 1e 5a"
        packets = [Packet(i,20*i,bytes.fromhex(v),HS) for i,v in enumerate(raw.split(),1)]
        self.path.write_bytes(b"".join(blocks(Capture(1,60000000,packets,1))))
        r = self.inspect("--hide-nak")
        self.assertEqual((r["packets"],r["matches"],r["traffic"]["naks"]),(13,6,3))

    def test_transaction_pages_and_packet_filters_are_independent(self):
        packets = (Packet(i, 20*i, b"\x69\x83\xe0" if i%2 else b"\x5a", HS)
                   for i in range(1, 10201))
        self.path.write_bytes(b"".join(blocks(Capture(1,60000000,packets,1))))
        for page in (0, 16, 19, 20):
            r = self.inspect("--hide-nak", "--protocol-page", str(page))
            t = r["traffic"]
            self.assertEqual((r["matches"], t["transactionCount"], t["page"]), (0,5100,page))
            entries = t["transactions"]
            self.assertEqual(len(entries), max(0, min(256, 5100-page*256)))
            if entries:
                self.assertEqual(entries[0]["first"], str(512*page+1))
                self.assertEqual(entries[-1]["last"], str(min(10200,512*(page+1))))
                self.assertEqual(entries[0]["reply"], "NAK")
            (self.folder/"result.json").unlink()

    def test_hide_nak_across_pages(self):
        # 2046 fixed size entries per block. The next block opens a new page.
        boundary = 2046 * 98
        def rows():
            for i in range(1,boundary):
                yield Packet(i,20*i,b"\xd2",HS)
            for i,v in enumerate(("e183e0","c3616263b6a8","5a","6983e0","1e"),boundary):
                yield Packet(i,20*i,bytes.fromhex(v),HS)
        self.path.write_bytes(b"".join(blocks(Capture(1,60000000,rows(),1))))
        r = self.inspect("--hide-nak","--filter","pid=OUT","--query","pid == NAK && direction == OUT")
        self.assertEqual((r["pages"],r["matches"]),(2,0))
        self.assertEqual(r["query"]["count"],1)
        self.assertEqual(r["query"]["rows"][0]["first"],str(boundary+2))
        (self.folder/"result.json").unlink()
        self.assertEqual(self.inspect("--hide-nak","--page","1")["matches"],2)

    def test_fold_global_query(self):
        raw = "6983e0 5a 6983e0 5a 6983e0 1e 6983e0 5a"
        packets = [Packet(i,20*i,bytes.fromhex(v),HS) for i,v in enumerate(raw.split(),1)]
        self.path.write_bytes(b"".join(blocks(Capture(1,60000000,packets,1))))
        r = self.inspect("--fold-nak","--query","transaction.reply == NAK && transaction.duration < 1us")
        self.assertEqual([e["nakCount"] for e in r["query"]["rows"]], [2,1])
        self.assertEqual(r["query"]["rows"][0]["spanTicks"],60)
        self.assertEqual(r["traffic"]["transactionCount"],4)

    def query_trace(self, rows, expr):
        self.path.write_bytes(b"".join(blocks(Capture(1, 60000000, rows, 1))))
        result = self.inspect("--query", expr)
        (self.folder/"result.json").unlink()
        self.assertFalse(result.get("analysis_warnings"))
        self.assertEqual((result["errors"], result["gaps"]), (0, 0))
        return result

    def test_bus_candidate_arrival_order_preserves_bot(self):
        w = Wire()
        w.t = 1000000
        w.control(128, 6, 512, 0, bytes.fromhex(
            "0902200001010080320904000002080650000705810200020007050102000200"))
        w.control(0, 9, 1, 0)
        split = len(w.rows)
        w.service(bytes.fromhex("555342430100000000000000000006")+bytes(16), endpoint=1)
        w.put(b"\xd2")
        w.service(bytes.fromhex("55534253010000000000000000"))
        w.put(b"\xd2")
        for pos in (0, split, len(w.rows)):
            marks = [Notice(pos+1, 220000, "mark", "BUS 1 10000 220000 25"),
                     Notice(pos+1, 700000, "mark", "BUS 1 10000 700000 24")]
            r = self.query_trace(w.rows[:pos]+marks+w.rows[pos:], "scsi.opcode == TEST_UNIT_READY")
            self.assertEqual((r["busEvents"], r["traffic"]["commands"], r["query"]["count"]), (1, 1, 1))

    def test_control_stall_keeps_setup_and_owner(self):
        w = Wire()
        w.put(token(0x2d, 3))
        w.put(data(0xc3, bytes.fromhex("8006000100001200")))
        w.put(b"\xd2")
        w.put(token(0x69, 3))
        w.put(b"\x1e")
        r = self.query_trace(w.rows, "control.request == GET_DESCRIPTOR && control.status == STALL")
        self.assertEqual((r["traffic"]["controls"], r["traffic"]["failedControls"]), (0, 1))
        self.assertEqual(r["query"]["count"], 1)
        self.assertEqual(r["query"]["rows"][0]["owner"], "1")
        self.assertEqual([t["owner"] for t in r["traffic"]["transactions"]], ["1", "1"])

    def test_partial_bulk_join_retains_last_nak(self):
        w = Wire()
        w.control(128, 6, 512, 0, bytes.fromhex(
            "0902200001010080320904000002ff0000000705810200020007050102000200"))
        w.control(0, 9, 1, 0)
        w.service(bytes(512))
        w.t += 500
        w.put(b"\xd2")
        w.service(None)
        w.put(b"\x5a")
        transfer = self.query_trace(w.rows, "transfer.nak_count >= 1")["query"]["rows"][0]
        nak = self.query_trace(w.rows, "transfer.nak_count >= 1 && transaction.reply == NAK")["query"]["rows"][0]
        self.assertEqual((transfer["last"], transfer["bytes"], transfer["nakCount"]), ("20", 512, 1))
        self.assertEqual((nak["owner"], nak["last"]), (transfer["owner"], transfer["last"]))

    def test_invalid_query_units(self):
        self.inspect("--query","transfer.duration > 12bytes",error=True)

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
