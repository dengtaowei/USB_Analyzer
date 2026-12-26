"""Generate small, CRC-valid USB bus traces. No camera or microphone data."""
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from usbana.io.blocks import blocks
from usbana.pipeline import analyze
from usbana.model import Capture, FS, HS, Notice, Packet

EXE = Path(os.environ.get('USB_SCOPE_EXE', Path(__file__).resolve().parents[1] /
                          'build/qt/UsbScope/UsbScope.exe'))
CLOCK = 60000000


def token(pid, bits):
    crc = 31
    for i in range(11):
        crc = (crc >> 1) ^ (20 if (crc ^ (bits >> i)) & 1 else 0)
    return struct.pack('<BH', pid, bits | ((crc ^ 31) << 11))


def data(pid, body):
    crc = 65535
    for v in body:
        crc ^= v
        for _ in range(8):
            crc = (crc >> 1) ^ (0xa001 if crc & 1 else 0)
    return bytes([pid]) + body + struct.pack('<H', crc ^ 65535)


def profile(kind='UAC1', endpoint=129, **kw):
    opts = dict(address=3, endpoint=endpoint, kind=kind, interval=1, max_packet=1024)
    if kind.startswith('UAC'):
        opts.update(channels=1, slot_bytes=2, sample_rate=48000)
    opts.update(kw)
    return opts


class Wire:
    def __init__(self, speed=HS):
        self.speed = speed
        self.rows = []
        self.t = self.slot = 0

    def put(self, raw, rx=False):
        self.rows.append(Packet(len(self.rows)+1, self.t, raw, self.speed, rx))
        self.t += 20

    def sof(self, count=1):
        for _ in range(count):
            self.slot += 1
            self.t = self.slot*(7500 if self.speed == HS else 60000)
            self.put(token(0xa5, (2047+self.slot//(8 if self.speed == HS else 1)) % 2048))

    def service(self, body, pid=0xc3, endpoint=129, broken=False):
        self.put(token(0x69 if endpoint & 128 else 0xe1, 3 | ((endpoint & 15) << 7)))
        if body is not None:
            payload = data(pid, body)
            if broken:
                payload = payload[:-1]+bytes([payload[-1] ^ 1])
            self.put(payload)

    def control(self, typ, code, value, index, body=b'', status=True):
        self.put(token(0x2d, 3))
        self.put(data(0xc3, struct.pack('<BBHHH', typ, code, value, index, len(body))))
        self.put(b'\xd2')
        for offset in range(0, len(body), 64):
            self.service(body[offset:offset+64], 0xc3 if offset//64 % 2 else 0x4b, typ & 128)
            self.put(b'\xd2')
        if status:
            self.service(b'', 0x4b, 128-(typ & 128))
            self.put(b'\xd2')

    def configure(self, desc):
        cfg = bytes([9, 2])+struct.pack('<H', 9+len(desc))+bytes([2, 1, 0, 128, 50])+desc
        self.control(128, 6, 512, 0, cfg)
        self.control(0, 9, 1, 0)


@unittest.skipUnless(EXE.exists(), 'Build Qt USB Scope first')
class IsoTest(unittest.TestCase):
    def inspect(self, wire, *profiles, invalid=False, timeline=False):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            src, out = folder/'events.uba', folder/'report.json'
            version = 2 if any(isinstance(p, Packet) and p.original for p in wire.rows) else 1
            src.write_bytes(b''.join(blocks(Capture(100, CLOCK, wire.rows, version))))
            args = [str(EXE), '--inspect', str(src), '--json', str(out)]
            if profiles:
                inp = folder/'profile.json'
                inp.write_text(json.dumps(profiles))
                args += ['--streams', str(inp)]
            p = subprocess.run(args, timeout=12)
            result = json.loads(out.read_text(encoding='utf-8'))
            self.assertEqual(p.returncode, int(invalid), result.get('error'))
            if not invalid:
                if timeline:
                    capture = Capture(100, CLOCK, wire.rows, version)
                    self.assertEqual(result['iso']['timeline'], analyze(capture)['timeline'])
                    return result['iso']
                return result['iso']['streams']

    def test_bus_timeline_matches_media_by_time_in_both_orders(self):
        for early in (False, True):
            w = Wire()
            for slot in (1, 2, 1001, 1002):
                w.slot = slot - 1
                w.sof()
                w.service(bytes(12))
                w.service(bytes([2, 0x82 | (slot & 1), 1]), endpoint=130)
            seq = 1 if early else len(w.rows) + 1
            marks = [Notice(seq, b, 'mark', 'BUS %d %d %d %d' % (kind, a, b, flags))
                     for kind, a, b, flags in (
                        (2, 16000, 212000, 9), (2, 16000, 6200000, 8),
                        (3, 6200000, 6200150, 9), (3, 6200000, 7400000, 8),
                        (4, 211000, 7400250, 0))]
            w.rows = marks + w.rows if early else w.rows + marks
            report = self.inspect(w, profile(), profile('UVC', 130), timeline=True)
            self.assertEqual(report['timeline']['correlated'], 1)
            gap, = report['timeline']['sof_breaks']
            self.assertEqual(gap['overlap'], ['suspend', 'resume', 'hs_blind'])
            self.assertEqual((gap['before_seq'], gap['after_seq']), (6, 11))
            for s in report['streams']:
                self.assertEqual((s['missing_slots'], s['services']), (0, 4))
                events = [e['code'] for e in s['events']]
                self.assertEqual(events.count('SUSPEND_RESUME'), 1)
                edge = s['events'][events.index('SUSPEND_RESUME')]
                self.assertEqual((edge['seq'], edge['sof_seq'], edge['frame'], edge['micro']),
                                 (11, 11, 124, -1))
                self.assertNotIn('CAPTURE_GAP', events)
                self.assertNotIn('FRAME_LONG', events)

    def test_physical_candidates_and_explicit_boundaries(self):
        for reason, label in ((None, 'SOF_GAP'), ('blind', 'HS_BLIND'),
                              ('candidate', 'RESET_CANDIDATE'), ('gap', 'CAPTURE_GAP'),
                              ('reset', 'RESET'), ('clock_loss', 'CLOCK_LOSS'),
                              ('truncated', 'TRUNCATED'), ('filtered', 'FILTERED')):
            w = Wire()
            w.sof()
            w.service(bytes(12))
            w.slot = 1000
            w.sof()
            w.service(bytes(12))
            if reason not in (None, 'blind', 'candidate'):
                w.rows.insert(3, Notice(4, 10000, reason, 'boundary'))
            if reason == 'candidate':
                w.rows += [Notice(7, 220000, 'mark', 'BUS 1 10000 220000 25'),
                           Notice(7, 700000, 'mark', 'BUS 1 10000 700000 24')]
            if reason:
                w.rows.append(Notice(7, 600000, 'mark', 'BUS 4 210000 600000 0'))
            report = self.inspect(w, profile(), timeline=True)
            codes = [e['code'] for e in report['streams'][0]['events']]
            self.assertIn(label, codes)
            self.assertEqual(report['timeline']['capture_gaps'], int(reason=='gap'))
            self.assertEqual(report['timeline']['resets'], int(reason=='reset'))
            self.assertEqual(len(report['timeline']['sof_breaks']), int(reason in (None, 'blind', 'candidate')))

    def test_sliced_lengths_without_fabricating_silence_or_mjpeg_damage(self):
        wire = Wire()
        for i in range(4):
            wire.sof()
            wire.service(bytes([12, 0x82 | (i & 1)]) + bytes(10) + b'\xff\xd8' +
                         bytes(500) + b'\xff\xd9')
            wire.service(bytes(96), endpoint=134)
        wire.sof()
        profiles = (profile('UVC', encoding='MJPEG'), profile(endpoint=134))
        baseline = self.inspect(wire, *profiles)
        for i, p in enumerate(wire.rows):
            if len(p.raw) >= 67:
                wire.rows[i] = p._replace(original=len(p.raw),raw=p.raw[:15],suffix=p.raw[-16:-2])
        actual = self.inspect(wire, *profiles)
        self.assertEqual([s['sliced'] for s in actual], [4,4])
        for before,after in zip(baseline,actual):
            for key in ('bytes','frames','pcm_frames','invalid','damaged_frames','partial_frames'):
                self.assertEqual(before[key], after[key], key)
        self.assertEqual(sum(s['frames'] for s in actual),4)
        self.assertEqual(sum(s['pcm_frames'] for s in actual),192)
        self.assertEqual(sum(s['all_zero'] for s in actual),0)

    def test_reject_unknown_direction_and_unbounded_profile(self):
        w = Wire()
        w.sof()
        self.inspect(w, profile(endpoint=128), invalid=True)
        self.inspect(w, profile(interval=20), invalid=True)
        self.inspect(w, profile(), profile(), invalid=True)

    def test_uac1_accepted_config_and_three_startup_zlps(self):
        w = Wire()
        w.configure(bytes.fromhex('090400000001010000 090401000001020000'
                                  '090401010101020000 07240101010100'
                                  '0b2402010102100180bb00 09058105c400040000'))
        w.control(1, 11, 1, 1)
        for b in [b'']*3+[bytes(96), b'', b'\1'*96]:
            w.sof(8)
            w.service(b)
        w.sof()
        w.control(1, 11, 0, 1)
        w.sof(8)
        w.service(b'')
        s, = self.inspect(w)
        self.assertEqual(s['kind'], 'UAC1')
        self.assertEqual((s['period_us'], s['sample_rate']), (1000, 48000))
        self.assertEqual((s['startup_zlp'], s['running_zlp'], s['all_zero']), (3, 1, 1))
        self.assertEqual((s['pcm_frames'], s['tokens'], s['valid_data']), (96, 6, 6))
        start = [e for e in s['events'] if e['code'] == 'ZLP_START']
        self.assertEqual(len(start), 3)
        for e in start:
            self.assertEqual(w.rows[e['sof_seq']-1].raw[0], 0xa5)
            self.assertEqual(w.rows[e['seq']-1].raw, token(0x69, 3 | 128))
            self.assertEqual(w.rows[e['end_seq']-1].raw, data(0xc3, b''))
        self.assertEqual([e['tick'] for e in s['events']], sorted(e['tick'] for e in s['events']))

    def test_uac2_type_i_clock_and_feedback(self):
        w = Wire()
        w.configure(bytes.fromhex('090400000001012000 08240a0801000000 1124020101020008010000000000000000'
                                  '090401010201022000 10240101000101000000020000000000'
                                  '062402010418 07050105000101 07058211040004'))
        w.control(0x21, 1, 256, 0x800, struct.pack('<I', 48000))
        w.control(1, 11, 1, 1)
        w.sof()
        w.service(bytes(48), endpoint=1)
        w.service(struct.pack('<I', 6*65536), endpoint=130)
        a, fb = self.inspect(w)
        self.assertEqual((a['kind'], a['clock_source'], a['sample_rate']), ('UAC2', 8, 48000))
        self.assertEqual((a['bits'], a['slot_bytes'], a['pcm_frames']), (24, 4, 6))
        self.assertEqual((fb['kind'], fb['feedback_hz']), ('Feedback', 48000))

    def test_no_blind_iso_or_failed_status(self):
        w = Wire()
        w.configure(bytes.fromhex('090401010101020000 07058105000101'))
        w.control(1, 11, 1, 1, status=False)
        w.sof()
        w.service(bytes(12))
        self.assertEqual(self.inspect(w), [])

    def test_audio_fs_fractional_playback_and_in_independent(self):
        w = Wire(FS)
        for i in range(21):
            w.sof()
            w.service(b'\x01'*(180 if i % 10 == 9 else 176), endpoint=1)
            w.service(b'\x01'*96)
        a, b = self.inspect(w, profile(speed='FS', max_packet=192),
                            profile(endpoint=1, speed='FS', max_packet=192, channels=2, sample_rate=44100))
        self.assertAlmostEqual(a['measured_hz'], 48000)
        self.assertAlmostEqual(b['bus_hz'], 44100)
        self.assertEqual(b['lengths'], {'176': 19, '180': 2})
        self.assertEqual(b['first_warning'], 0)

    def test_errors_vs_missing_token_vs_gap(self):
        w = Wire()
        w.sof()
        w.service(bytes(12))
        w.sof(2)
        w.service(None)
        w.sof()
        w.service(bytes(12), broken=True)
        w.sof()
        w.service(b'X')
        w.sof()
        w.service(bytes(12))
        w.rows.append(Notice(len(w.rows)+1, w.t, 'gap', 'fifo lost 1 packets'))
        w.sof(5)
        w.service(bytes(12))
        s, = self.inspect(w, profile())
        self.assertEqual((s['missing_slots'], s['without_data'], s['invalid'], s['misaligned']), (1, 1, 1, 1))
        self.assertIn('CAPTURE_GAP', [e['code'] for e in s['events']])

    def test_hs_multiple_transactions_in_one_service(self):
        w = Wire()
        for i in range(2):
            w.sof()
            for pid in (0x87, 0x4b, 0xc3):
                w.service(b'\x01'*4, pid)
            for pid in (0x0f, 0x0f, 0x87):
                w.service(b'\x01'*4, pid, 1)
        a, b = self.inspect(w, profile(transactions=3), profile(endpoint=1, transactions=3))
        for s in [a, b]:
            self.assertEqual((s['invalid'], s['services'], s['valid_data'], s['pcm_frames']), (0, 2, 6, 12))

    def test_uvc_fragmented_payload_and_interruption(self):
        w = Wire()
        w.sof()
        w.service(bytes.fromhex('0c8e01000000020000000100ffd8'), 0x4b)
        w.service(bytes.fromhex('ffffffffd9'))
        w.sof(1)
        w.service(bytes.fromhex('0281ffd8'))
        w.sof()
        w.service(bytes.fromhex('0283ffd9'))
        w.sof()
        w.service(bytes.fromhex('02c2ffd8ffd9'))
        w.sof()
        w.service(bytes.fromhex('0281ffd8'))
        w.sof()
        w.service(bytes.fromhex('0282ffd8ffd9'))
        w.sof()
        w.service(bytes.fromhex('0c80'))
        s, = self.inspect(w, profile('UVC', transactions=2, encoding='MJPEG'))
        self.assertEqual((s['frames'], s['damaged_frames'], s['partial_frames']), (3, 1, 1))
        self.assertEqual((s['pts_frames'], s['scr_frames'], s['device_errors'], s['invalid']), (1, 1, 1, 1))
        self.assertEqual(s['fps'], 4000)

    def test_hs_bad_pid_and_capture_end_are_not_zlp(self):
        w = Wire()
        w.sof()
        w.service(b'', 0x4b)
        w.sof()
        w.service(None)
        s, = self.inspect(w, profile(transactions=2))
        self.assertEqual((s['invalid'], s['startup_zlp'], s['without_data']), (1, 0, 0))
        self.assertIn('CAPTURE_EDGE', [e['code'] for e in s['events']])

    def test_control_marker_requires_entity_and_status(self):
        w = Wire()
        w.configure(bytes.fromhex('09040000000e010000 1224020101020000000000000000030e0000'
                                  '09040101010e020000 07058105400001'))
        w.control(1, 11, 1, 1)
        w.control(0x21, 1, 0x0300, 0x0100, bytes([1]), status=False)
        w.control(0x21, 1, 0x0300, 0x0200, bytes([1]))
        w.control(0x21, 1, 0x0300, 0x0100, bytes([0]))
        s, = self.inspect(w)
        self.assertEqual([(e['code'], e['value']) for e in s['events']], [('AE_PRIORITY', 0)])

    def test_pcm_adjustment_not_marked_as_drop(self):
        w = Wire()
        for n in [96, 96, 94, 96]:
            w.sof(8)
            w.service(bytes([1])*n)
        s, = self.inspect(w, profile(interval=4))
        self.assertEqual((s['first_warning'], s['pcm_frames']), (0, 191))
        change, = (e for e in s['events'] if e['code']=='PCM_VARIATION')
        self.assertEqual(change['value'], 47)
        self.assertEqual(len(w.rows[change['end_seq']-1].raw), 97)

    def test_sof_discontinuity_does_not_assert_missing_device_data(self):
        w = Wire()
        w.sof()
        w.service(b'X'*12)
        w.slot += 5
        w.sof()
        w.service(b'X'*12)
        w.sof()
        s, = self.inspect(w, profile())
        self.assertEqual(s['missing_slots'], 0)
        self.assertGreater(s['uncertain'], 0)
        self.assertNotIn('measured_hz', s)
