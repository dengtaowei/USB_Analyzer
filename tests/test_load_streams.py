"""Exercise the real Qt agent. Set USB_SCOPE_GUI_EXE to a build with qoffscreen."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time
import unittest
from unittest.mock import patch

from desktop.scope_channel import exchange
from desktop.scope_mcp import Window
from usbana.io.blocks import blocks
from usbana.model import Capture, FS, Notice
if __package__:
    from .test_iso import CLOCK, Wire, data, token
else:
    from test_iso import CLOCK, Wire, data, token


PROFILE = dict(kind='UAC1', address=1, endpoint=1, speed='FS', interval=1,
               max_packet=192, transactions=1, channels=2, slot_bytes=2,
               bits=16, sample_rate=48000)


def midstream(folder):
    wire = Wire(FS)
    payload = data(0xc3, b'\x01' * 192)
    for i in range(2100):
        wire.sof()
        wire.t += i % 7
        wire.put(token(0xe1, 1 | (1 << 7)))
        wire.put(payload)
    archive = folder / '中途 抓包.uba'
    archive.write_bytes(b''.join(blocks(Capture(100, CLOCK, wire.rows, 1))))
    profile = folder / '音频 端点.json'
    profile.write_text(json.dumps([PROFILE], indent=2), encoding='utf-8')
    return archive, profile


@unittest.skipUnless(os.environ.get('USB_SCOPE_GUI_EXE'), 'Set USB_SCOPE_GUI_EXE for Qt agent tests')
class LoadStreamsTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)
        env = patch.dict(os.environ, QT_QPA_PLATFORM='offscreen', XDG_RUNTIME_DIR=temp.name,
                         XDG_DATA_HOME=temp.name, XDG_CONFIG_HOME=temp.name)
        env.start()
        self.addCleanup(env.stop)
        proc = subprocess.Popen([os.environ['USB_SCOPE_GUI_EXE'], '--agent'])
        self.addCleanup(proc.wait, timeout=10)
        self.addCleanup(proc.terminate)
        self.window = Window(proc.pid)
        deadline = time.monotonic() + 10
        while True:
            try:
                exchange(proc.pid, {'op': 'status'})
                break
            except OSError:
                if proc.poll() is not None or time.monotonic() >= deadline:
                    raise
                time.sleep(.05)

    def step(self, op, value='', error=None, **expect):
        value = value if isinstance(value, list) else str(value)
        reply = self.window.call('scope_step', dict(op=op, value=value, expect=expect))
        state = json.loads(reply['content'][0]['text'])
        self.assertEqual(reply['isError'], bool(error), state.get('error'))
        self.assertEqual(state['checked'], not error)
        self.assertEqual(state['review']['passed'], not error)
        self.assertEqual(len(reply['content']), 3)  # state and two verified PNGs
        if error:
            self.assertIn(error, state['error'])
            self.window.call('scope_observe', {})
        return state

    def test_midstream_audio(self):
        archive, profile = midstream(self.folder)
        self.window.call('scope_observe', {})
        self.step('loadStreams', profile, error='请先打开归档')
        initial = self.step('open', archive, streamCount=0, streamConfig=[], streamAddresses=[1])
        candidate, = initial['streamCandidates']
        self.assertEqual((candidate['address'], candidate['endpoint'], candidate['speed']), (1, 1, 'FS'))
        self.assertEqual(candidate['lengths'], {'192': 2100})
        self.assertAlmostEqual(candidate['period_us'], 1000, delta=.01)
        self.assertEqual(candidate['recommended'], dict(max_packet=192, interval=1, transactions=1))
        self.step('loadStreams', profile, error='请先打开等时分析')
        self.step('streams', 'on')
        self.step('loadStreams', profile.name, error='绝对路径')
        loaded = self.step('loadStreams', profile, streamProfile=profile.as_posix(), busy=False,
                           streamCount=1, streamKind='UAC1', streamBusRate=48000, pcmFrames=2100 * 48)
        self.assertAlmostEqual(loaded['streamRate'], 48000, delta=.01)  # token timing varies
        self.step('setStreams', [PROFILE], streamProfile='', streamConfig=[PROFILE], streamCount=1,
                  streamRate=loaded['streamRate'], pcmFrames=loaded['pcmFrames'], eventCount=loaded['eventCount'])
        self.step('stream', 1)
        self.step('metric', 1)
        self.step('metric', 2)
        selected = self.step('event', 2, eventSeq='3002')

        bad = self.folder / '错误 配置.json'
        invalid = json.dumps([PROFILE, dict(PROFILE, endpoint=2, bits=17)])
        for content, error in [(None, '文件不存在'), ('[{', 'JSON'), (invalid, 'bits')]:
            if content is not None:
                bad.write_text(content, encoding='utf-8')
            failed = self.step('loadStreams', bad, error=error)
            for key in ('file', 'streamProfile', 'streamCount', 'pcmFrames', 'metric', 'eventRow', 'eventSeq'):
                self.assertEqual(failed[key], selected[key], key)
        for value, error in [([], '1 至 32'), ([PROFILE, PROFILE], '重复'),
                             ([dict(PROFILE, transactions=2)], 'transactions'), ('[]', 'JSON 数组')]:
            failed = self.step('setStreams', value, error=error)
            self.assertEqual(failed['streamConfig'], [PROFILE])
            self.assertEqual(failed['eventSeq'], selected['eventSeq'])
        self.step('locate', seq=selected['eventSeq'], streams=False, selectedPid='OUT')
        self.step('open', archive, streamProfile='', streamConfig=[], streamCount=0)

    def test_selection_and_replay_lifetimes(self):
        archive, config = midstream(self.folder)
        self.window.call('scope_observe', {})
        self.step('open', archive)
        self.step('streams', 'on')
        self.step('loadStreams', config)
        self.step('metric', 3)
        self.step('audioChannel', 1)
        self.step('audioRange', '000100:0148', audioRange='100:148')
        self.step('audioViewport', '00080:0160', audioViewport='80:160')
        self.step('metric', 1)
        before = self.step('metric', 3, audioChannel=1, audioRange='100:148', audioViewport='80:160')
        original = archive.read_bytes()
        archive.write_bytes(b'incomplete')
        after = self.step('setStreams', [dict(PROFILE, endpoint=2)], error='重新分析失败')
        for key in ('ok', 'last', 'streamProfile', 'streamConfig', 'streamCount', 'matches',
                    'audioRange', 'audioViewport', 'audioLevels', 'audioChannel', 'audioHit'):
            self.assertEqual(after[key], before[key], key)
        wav = self.folder / '保留选段.wav'
        self.step('exportWav', wav)
        self.assertEqual(wav.read_bytes()[44:], bytes([1])*48*4)
        archive.write_bytes(original)
        self.step('setStreams', [PROFILE], streamProfile='', streamCount=1)
        self.step('metric', 3, audioRange='0:100800')

    def test_wave_packet_and_cross_page_export(self):
        w = Wire(FS)
        # 68,000 services cross the 200,000-packet page boundary and force
        # both the private sample index and preview compaction to be used.
        payload = data(0xc3, bytes([0x10, 0, 0, 0])*48)
        out = token(0xe1, 1 | (1 << 7))
        for i in range(68000):
            w.sof()
            w.put(out)
            w.put(payload)
        path = self.folder / 'long.uba'
        path.write_bytes(b''.join(blocks(Capture(101, CLOCK, w.rows, 1))))
        del w
        self.window.call('scope_observe', {})
        self.step('open', path)
        self.step('streams', 'on')
        self.step('setStreams', [PROFILE], pcmFrames=68000*48)
        state = self.step('metric', 3)
        self.assertEqual(state['audioHit']['data'], '3')
        self.assertEqual([i['peak'] for i in state['audioLevels']], [16, 0])
        self.step('audioChannel', 1)
        self.step('audioOrigin', 'first')
        self.step('audioLow', '-54:50')
        selected = self.step('audioRange', '6142:6146')
        self.step('audioViewport', 'all', audioRange='6142:6146')
        self.step('audioViewport', 'selection', audioViewport='6142:6146')
        wav = self.folder / '选取 四帧.wav'
        self.step('exportWav', wav)
        self.assertEqual(wav.read_bytes()[44:], bytes([0x10, 0, 0, 0])*4)
        self.step('exportWav', wav, error='无法新建')
        self.step('audioLocate', 'data:%d' % (68000*48-1), seq='204000', page=2)
        state = self.step('streams', 'on')
        self.assertEqual(state['audioHit']['end'], 68000*48)
        self.assertEqual(state['audioRange'], '6142:6146')
        self.assertEqual(state['audioLevels'], selected['audioLevels'])
        self.assertNotEqual(state['audioViewport'], state['audioRange'])
        second = self.folder / '定位后.wav'
        self.step('exportWav', second)
        self.assertEqual(wav.read_bytes(), second.read_bytes())
        self.step('audioLocate', 'sof:0', seq='1', page=1)

    def test_gap_packet_location_and_orphan(self):
        w = Wire(FS)
        for i in range(20):
            w.sof()
            w.service(bytes([i+1, 0])*48)
        # GAP before token 32, then another inside the following transaction.
        w.rows.insert(35, Notice(36, w.rows[35].ticks-1, 'gap', 'mid'))
        w.rows.insert(31, Notice(32, w.rows[31].ticks-1, 'gap', 'post'))
        path = self.folder / 'gaps.uba'
        path.write_bytes(b''.join(blocks(Capture(102, CLOCK, w.rows, 1))))
        self.window.call('scope_observe', {})
        self.step('open', path)
        self.step('streams', 'on')
        self.step('setStreams', [dict(PROFILE, address=3, endpoint=129, channels=1)], pcmFrames=912)
        self.step('metric', 3)
        self.step('audioRange', '1:48')
        self.step('audioLocate', 'data:480', seq='33')
        state = self.step('streams', 'on', audioRange='1:48')
        hit = state['audioHit']
        self.assertEqual((hit['token'], hit['data'], hit['sof']), ('32', '33', '0'))
        self.assertEqual((hit['begin'], hit['end']), (480, 528))
        self.step('audioLocate', 'sof', error='没有可靠的 SOF')
        self.step('audioLocate', 'packet:33', seq='33')
        self.step('row', 36)
        state = self.step('streams', 'on', audioRange='1:48')
        self.assertEqual(state['audioHit']['data'], '0')
