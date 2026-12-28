"""USB Scope P0: generated wire traffic, plus optional local read-only fixtures."""
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import wave

from usbana.io.blocks import blocks
from usbana.model import Capture, FS, HS, Notice
if __package__:
    from .test_iso import CLOCK, EXE, Wire, profile, token
else:
    from test_iso import CLOCK, EXE, Wire, profile, token


@unittest.skipUnless(EXE.is_file(), 'Build USB Scope first')
class AudioTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.folder = Path(directory.name)

    def inspect(self, wire, config=None, *extra, wav=True):
        src = wire
        if isinstance(wire, Wire):
            src = self.folder / 'trace.uba'
            src.write_bytes(b''.join(blocks(Capture(100, CLOCK, wire.rows, 1))))
        report = self.folder / 'analysis.json'
        config_path = self.folder / '端点 参数.json'
        config_path.write_text(json.dumps([config or profile(speed='FS', max_packet=192)]))
        self.audio = self.folder / '原始 选区.wav'
        args = [str(EXE), '--inspect', str(src), '--streams', str(config_path), '--json', str(report)]
        if wav:
            args.extend(['--wav', str(self.audio)])
        p = subprocess.run(args + list(extra), timeout=30)
        result = json.loads(report.read_text(encoding='utf-8'))
        self.assertEqual(p.returncode, 0, result.get('error'))
        return result['iso']['streams']

    def test_zlp_silence_missing_crc_and_gap(self):
        w = Wire(FS)
        for body in (b'', bytes(96), b'', b'\x01' * 96, None):
            w.sof()
            w.service(body)
        w.sof()
        w.service(bytes(96), broken=True)
        w.sof()
        w.service(bytes(96))
        w.sof(2)
        w.service(bytes(96))
        w.rows.append(Notice(len(w.rows)+1, w.t, 'gap', 'fifo lost 1 packets'))
        w.sof()
        w.service(b'')
        w.sof()
        w.service(bytes(96))
        s, = self.inspect(w)
        self.assertEqual((s['zlp_total'], s['unknown_zlp'], s['running_zlp'], s['startup_zlp']), (3, 2, 1, 0))
        self.assertEqual((s['without_data'], s['missing_slots'], s['all_zero']), (1, 1, 4))
        a = s['audio']
        self.assertEqual((a['checksum_errors'], a['capture_gaps']), (1, 1))
        self.assertEqual(a['active']['cycles'], 6)
        self.assertEqual(a['active']['frames'], 240)
        self.assertEqual(a['active']['bus_hz'], 40000)
        self.assertEqual(a['active']['clock_intervals'], 2)
        with wave.open(str(self.audio)) as inp:
            self.assertEqual(inp.getnframes(), 240)
            self.assertEqual(inp.readframes(48), bytes(96))
        gaps = json.loads(Path(str(self.audio)+'.gaps.json').read_text())
        self.assertIn('NO_RESPONSE', [g['reason'] for g in gaps])
        self.assertIn('NO_TOKEN', [g['reason'] for g in gaps])
        self.assertFalse(next(g for g in gaps if g['reason']=='CAPTURE_GAP')['duration_known'])
        self.assertFalse(any(g['inserted_frames'] for g in gaps))

    def test_gap_boundaries_preserve_only_whole_transactions(self):
        for name, index in [('base', None), ('pre', 30), ('post', 31), ('mid', 32), ('after', 33)]:
            for ep in (129, 1):
                with self.subTest(case=name, ep=ep), tempfile.TemporaryDirectory() as sub:
                    self.folder = Path(sub)
                    w = Wire(FS)
                    pcm = []
                    for value in range(1, 21):
                        w.sof()
                        body = struct.pack('<h', value) * 48
                        w.service(body, endpoint=ep)
                        if name != 'mid' or value != 11:
                            pcm.append(body)
                    if index is not None:
                        w.rows.insert(index, Notice(index+1, w.rows[index].ticks-1, 'gap', 'unknown'))
                    s, = self.inspect(w, profile(endpoint=ep, speed='FS', max_packet=96), '--fill-silence')
                    a = s['audio']
                    self.assertEqual(s['tokens'], 20)
                    self.assertEqual(s['valid_data'], len(pcm))
                    self.assertEqual(s['missing_slots'], 0)
                    self.assertEqual(a['frames'], len(pcm)*48)
                    self.assertEqual(a['unanchored_frames'], 48 if name=='post' else 0)
                    self.assertEqual(a['full']['clock_intervals'],
                                     dict(base=19, pre=18, post=17, mid=17, after=18)[name])
                    self.assertEqual(a['full']['bus_hz'], 48000)
                    self.assertEqual(self.audio.read_bytes()[44:], b''.join(pcm))
                    gaps = json.loads(Path(str(self.audio)+'.gaps.json').read_text())
                    self.assertEqual([g['reason'] for g in gaps], [] if name=='base' else ['CAPTURE_GAP'])
                    self.assertFalse(any(g['duration_known'] or g['inserted_frames'] for g in gaps))

    def test_unanchored_audio_and_zero_data(self):
        w = Wire(FS)
        w.service(bytes(96))
        w.service(bytes(96))
        w.sof()
        w.service(b'')
        w.sof()
        w.service(bytes(96))
        w.rows[5:5] = [Notice(6, 60005, 'gap', 'a'), Notice(6, 60010, 'gap', 'b')]
        s, = self.inspect(w)
        a = s['audio']
        self.assertEqual((a['capture_gaps'], a['capture_breaks']), (2, 1))
        self.assertEqual((a['frames'], a['unanchored_frames'], a['unanchored_services']), (144, 96, 3))
        self.assertEqual((s['zlp_total'], s['unknown_zlp']), (1, 1))
        self.assertEqual(a['first_by_reason']['ZLP_UNKNOWN']['sof_seq'], 0)
        self.assertEqual((a['full']['cycles'], a['full']['clock_intervals']), (1, 0))
        self.assertNotIn('measured_hz', s)

    def test_unanchored_hs_requires_full_pid_group(self):
        w = Wire(HS)
        w.service(bytes(8), pid=0x4b)
        w.service(bytes(4))
        w.service(bytes(4))  # could be the end of an incomplete service
        w.sof()
        w.service(bytes(12))
        s, = self.inspect(w, profile(speed='HS', transactions=2))
        self.assertEqual((s['audio']['frames'], s['audio']['unanchored_frames']), (12, 6))
        self.assertEqual(self.audio.read_bytes()[44:], bytes(24))

    def test_pcm_signed_and_interleaved(self):
        for width, bits in [(2, 16), (3, 24), (4, 24), (4, 32)]:
            with self.subTest(width=width, bits=bits), tempfile.TemporaryDirectory() as sub:
                self.folder = Path(sub)
                high = 1 << (bits-1)
                values = [-high, high-1, -1, 1, 0, 0]
                body = b''.join((x << (8*width-bits)).to_bytes(width, 'little', signed=True) for x in values)
                w = Wire(FS)
                w.sof()
                w.service(body)
                s, = self.inspect(w, profile('UAC2', speed='FS', max_packet=192, channels=2, slot_bytes=width, bits=bits))
                left, right = s['audio']['channels']
                self.assertEqual((left['peak'], right['peak']), (high, high-1))
                self.assertEqual((left['clipped'], right['clipped']), (1, 1))
                self.assertAlmostEqual(left['dc'], (-high-1)/3)
                file = self.audio.read_bytes()
                self.assertEqual(file[file.index(b'data')+8:], body)
                if width == 4 and bits == 24:
                    self.assertEqual(struct.unpack_from('<H', file, 38)[0], 24)

    def test_control_outcomes_do_not_overwrite_readback(self):
        w = Wire(FS)
        w.control(1, 11, 1, 2)
        w.control(0x21, 1, 0x100, 0x500, b'\x01')
        w.control(0xa1, 0x81, 0x200, 0x500, struct.pack('<h', -512))
        w.control(0xa1, 0x82, 0x200, 0x500, struct.pack('<h', -2048))
        w.control(0x21, 1, 0x200, 0x500, bytes(2), status=False)
        w.put(token(0x69, 3))
        w.put(b'\x1e')
        for body in (b'', bytes(96)):
            w.sof()
            w.service(body)
        w.control(0x21, 1, 0x100, 0x500, b'\x00', status=False)
        s, = self.inspect(w, profile(speed='FS', max_packet=192, interface=2, alt=1))
        a = s['audio']
        self.assertEqual((s['startup_zlp'], a['state']['mute'], a['state']['volume']), (1, 1, -512))
        self.assertEqual(a['state']['volume/0/5/0/current']['db'], -2)
        self.assertEqual(a['state']['volume/0/5/0/min']['db'], -8)
        self.assertEqual([v['status'] for v in a['controls']][-2:], ['STALL', 'INCOMPLETE'])
        self.assertLess(a['data_ms'], a['pcm_ms'])

    def test_clock_loss_resets_unanchored_pcm(self):
        w = Wire(FS)
        w.service(bytes(96))
        w.rows.append(Notice(3, 42, 'clock_loss', 'clock lost'))
        w.sof()
        w.service(b'')
        w.sof()
        w.service(bytes(96))
        s, = self.inspect(w, None, '--fill-silence')
        self.assertEqual((s['unknown_zlp'], s['running_zlp']), (1, 0))
        gaps = json.loads(Path(str(self.audio)+'.gaps.json').read_text())
        self.assertEqual([(g['reason'], g['inserted_frames']) for g in gaps],
                         [('CLOCK_LOSS', 0), ('ZLP_UNKNOWN', 0)])
        with wave.open(str(self.audio)) as wav:
            self.assertEqual(wav.getnframes(), 96)

    def test_manual_rate_survives_reactivation(self):
        w = Wire(FS)
        w.control(1, 11, 1, 1)
        w.sof()
        w.service(bytes(96))
        w.control(0x22, 1, 0x100, 129, (44100).to_bytes(3, 'little'))
        w.sof()
        w.service(bytes(88))
        w.control(1, 11, 0, 1)
        w.sof()
        w.control(1, 11, 1, 1)
        w.sof()
        w.service(bytes(88))
        streams = self.inspect(w, profile(speed='FS', max_packet=192, interface=1, alt=1), '--stream', '3')
        self.assertEqual([s['sample_rate'] for s in streams], [48000, 44100, 44100])
        self.assertEqual(streams[-1]['audio']['state']['sample_rate'], 44100)
        with wave.open(str(self.audio)) as wav:
            self.assertEqual(wav.getframerate(), 44100)

    def test_current_control_outlives_event_history(self):
        w = Wire(FS)
        w.control(0x21, 1, 0x100, 0x500, bytes([1]))
        for _ in range(256):
            w.sof()
            w.control(0x21, 1, 0x200, 0x500, bytes(2))
            w.service(bytes(96))
        w.control(0x22, 1, 0x100, 129, (44100).to_bytes(3, 'little'))
        w.sof()
        w.service(bytes(88))
        _, second = self.inspect(w, wav=False)
        a = second['audio']
        self.assertEqual(len(a['controls']), 256)
        self.assertEqual(a['state']['mute'], 1)
        self.assertEqual(a['state']['mute/0/5/0/current']['raw'], 1)

    def test_ambiguous_feature_units_keep_separate_values(self):
        w = Wire(FS)
        w.control(0x21, 1, 0x100, 0x500, bytes([1]))
        w.control(0x21, 1, 0x100, 0x600, bytes([0]))
        w.sof()
        w.service(bytes(96))
        s, = self.inspect(w, wav=False)
        state = s['audio']['state']
        self.assertEqual(state['mute'], 'unknown')
        self.assertEqual(state['mute/0/5/0/current']['raw'], 1)
        self.assertEqual(state['mute/0/6/0/current']['raw'], 0)

    def test_rate_change_splits_stream(self):
        w = Wire(FS)
        w.sof()
        w.service(bytes(96))
        w.control(0x22, 1, 0x100, 129, (44100).to_bytes(3, 'little'))
        for i in range(11):
            w.sof()
            w.service(bytes(90 if i%10==9 else 88))
        first, second = self.inspect(w, None, '--stream', '2')
        self.assertEqual((first['sample_rate'], second['sample_rate']), (48000, 44100))
        self.assertEqual(second['bus_hz'], 44100)
        self.assertEqual(second['missing_slots'], 0)
        with wave.open(str(self.audio)) as wav:
            self.assertEqual(wav.getframerate(), 44100)
            self.assertEqual(wav.getnframes(), 485)

    @unittest.skipUnless(os.getenv('USB_SCOPE_UAC_DIR'), 'Set USB_SCOPE_UAC_DIR for local playback and recording')
    def test_local_audio_archives(self):
        root = Path(os.environ['USB_SCOPE_UAC_DIR'])
        for name, ep, n, size in [('105247-002', 1, 2, 240000), ('105418-485', 130, 1, 239856)]:
            with self.subTest(ep=ep), tempfile.TemporaryDirectory() as temp:
                self.folder = Path(temp)
                path = root / ('20261228-'+name+'-fs-raw.uba')
                digest = hashlib.sha256(path.read_bytes()).digest()
                s, = self.inspect(path, profile(address=1, endpoint=ep, speed='FS', max_packet=192, channels=n))
                self.assertEqual(hashlib.sha256(path.read_bytes()).digest(), digest)
                a = s['audio']
                self.assertEqual((s['tokens'], s['valid_data'], a['frames']), (5000, 5000, size))
                self.assertEqual(a['active']['bus_hz'], 48000)
                self.assertEqual((a['state']['mute'], a['state']['volume']), ('unknown', 'unknown'))
                with wave.open(str(self.audio)) as wav:
                    self.assertEqual((wav.getnframes(), wav.getframerate(), wav.getnchannels()), (size, 48000, n))
                    samples = struct.unpack('<%dh' % (size*n), wav.readframes(size))
                peak = 20 * math.log10(max(map(abs, samples))/32768)
                self.assertAlmostEqual(a['channels'][0]['peak_dbfs'], peak)
                if n==2:
                    self.assertAlmostEqual(peak, -30.1, delta=.01)
                    self.assertEqual((s['first_token'], a['first_data']), (2132, 2133))
                    self.assertEqual(samples[0::2], samples[1::2])
                    crossings = sum(x<=0<y for x,y in zip(samples[0::2],samples[2::2]))
                    self.assertEqual(crossings/5, 1000)
                else:
                    self.assertAlmostEqual(peak, -61.06, delta=.01)
                    self.assertAlmostEqual(a['channels'][0]['rms_dbfs'], -84.96, delta=.01)
                    self.assertEqual((s['unknown_zlp'],s['zlp_total'],s['running_zlp']), (3,3,0))
                    first = a['first_by_reason']['ZLP_UNKNOWN']
                    self.assertEqual((first['seq'], first['end_seq']), (2635, 2636))
                    self.assertEqual([e['end_seq'] for e in s['events'] if e['code']=='ZLP_UNKNOWN'], [2636,2639,2642])
                    self.assertEqual([p['pcm_frames'] for p in s['points']], [47856]+[48000]*4)
