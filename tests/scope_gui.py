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
@unittest.skipUnless(os.environ.get('USB_SCOPE_GUI_EXE'), 'Set USB_SCOPE_GUI_EXE for Qt agent tests')
class ScopeGuiTest(unittest.TestCase):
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
