"""Host backend selection, USB0 framing and optional local GUI bridge."""
import ctypes
import os
from pathlib import Path
import socket
import sys
import tempfile
import unittest
from unittest.mock import MagicMock, Mock, PropertyMock, patch

from desktop import scope_channel
from usbana.extensions import backend
from usbana.io import linux_usb, winusb
from usbana.io.transport import read_exact
from usbana.io.usb_devices import NAV7020


class HostTests(unittest.TestCase):
    def test_windows_keeps_winusb_and_named_pipes(self):
        with patch.object(sys, "platform", "win32"):
            self.assertIs(backend("usb0"), winusb.connect)
            self.assertEqual(scope_channel.endpoint(42), r"\\.\pipe\UsbScope-UI-42")
            with patch("builtins.open", create=True) as op, \
                    patch.object(scope_channel, "_pipe_available", side_effect=[0, 15]):
                pipe = op.return_value.__enter__.return_value
                pipe.write.side_effect = len
                pipe.read.return_value = b'{"busy":false}\n'
                self.assertEqual(scope_channel.exchange(42, {"op": "status"}), {"busy": False})
                op.assert_called_once_with(r"\\.\pipe\UsbScope-UI-42", "r+b", buffering=0)

    def test_linux_local_channel_and_usb(self):
        with patch.object(sys, "platform", "linux"), patch.dict("os.environ", XDG_RUNTIME_DIR="/run/user/15"):
            self.assertIs(backend("usb0"), linux_usb.connect)
            self.assertEqual(scope_channel.endpoint(42), "/run/user/15/UsbScope-UI-42")
            self.assertIs(backend("usbana.io.winusb:connect"), winusb.connect)

    def test_board_matches_device_definition(self):
        script = (Path(__file__).resolve().parents[1] / "ps/usb0/usb0-init").read_text()
        self.assertIn("echo 0x%04x >idVendor" % NAV7020.vid, script)
        self.assertIn("echo 0x%04x >idProduct" % NAV7020.pid, script)
        self.assertIn("echo %s >strings/0x409/serialnumber" % NAV7020.serial, script)

    def test_windows_device_path_and_endpoints(self):
        path = "usb#vid_%04x&pid_%04x#%s#" % (NAV7020.vid, NAV7020.pid, NAV7020.serial)
        def size(out, *_):
            out._obj.value = len(path)+2
            return 0

        def enum(guid, _, out, *args):
            out.value = path
            return 0

        def query(handle, alt, index, out):
            pipe = out._obj
            pipe.type, pipe.address, pipe.maxpacket = 2, (1, 129)[index], 512
            return 1

        api = Mock()
        api.CM_Get_Device_Interface_List_SizeW.side_effect = size
        api.CM_Get_Device_Interface_ListW.side_effect = enum
        api.WinUsb_QueryPipe.side_effect = query
        with patch.object(ctypes, "WinDLL", return_value=api, create=True):
            self.assertEqual(winusb._paths(winusb.GUID, NAV7020), [path])
            link = winusb.Link(api, 1, NAV7020.timeout_ms)
            self.assertEqual(link.pipes, {0: 1, 128: 129})
            self.assertEqual([call[0][4]._obj.value for call in api.WinUsb_SetPipePolicy.call_args_list],
                             [NAV7020.timeout_ms] * 2)

    @unittest.skipUnless(sys.platform.startswith("linux"), "Unix socket discovery")
    def test_unix_stale_socket_is_ignored(self):
        with tempfile.TemporaryDirectory() as root, patch.dict(os.environ, XDG_RUNTIME_DIR=root):
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as stale:
                stale.bind(scope_channel.endpoint(10))
            with self.assertRaises(ValueError):
                scope_channel.discover()
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as live:
                live.bind(scope_channel.endpoint(20))
                live.listen()
                self.assertEqual(scope_channel.discover(), 20)
                self.assertTrue(Path(scope_channel.endpoint(10)).exists())
                with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as other:
                    other.bind(scope_channel.endpoint(30))
                    other.listen()
                    with self.assertRaises(ValueError):
                        scope_channel.discover()

    def test_long_query_and_split_reply(self):
        with patch.object(sys, "platform", "linux"), patch.dict(os.environ, XDG_RUNTIME_DIR="/tmp"), \
                patch("desktop.scope_channel.socket.socket") as sock:
            stream = sock.return_value.__enter__.return_value
            stream.recv.side_effect = [b'{"ready":', b'true}\n']
            self.assertTrue(scope_channel.exchange(12, {"op": "trafficQuery"})["ready"])
            self.assertGreater(stream.settimeout.call_args[0][0], 180)
            stream.sendall.assert_called_once()

    def test_pipe_timeout_before_read(self):
        pipe = Mock()
        with patch.object(scope_channel, "_pipe_available", return_value=0), \
                patch("desktop.scope_channel.time.monotonic", side_effect=[0, 2]):
            with self.assertRaisesRegex(TimeoutError, "Observe"):
                scope_channel._pipe_read(pipe, 1024, 1)
        pipe.read.assert_not_called()


class LinuxUsbTests(unittest.TestCase):
    def setUp(self):
        self.usb = Mock()
        self.dev = Mock(serial_number=NAV7020.serial)
        self.usb.core.find.return_value = [self.dev]
        modules = {"usb": self.usb, "usb.core": self.usb.core, "usb.util": self.usb.util}
        imports = patch.dict(sys.modules, modules)
        imports.start()
        self.addCleanup(imports.stop)
        self.interface = MagicMock(bInterfaceNumber=0, bInterfaceClass=255, bNumEndpoints=2)
        self.endpoints = [Mock(bEndpointAddress=i, bmAttributes=2, wMaxPacketSize=512) for i in (129, 1)]
        self.interface.__iter__.return_value = self.endpoints
        self.dev.get_active_configuration.return_value = [self.interface]

    def test_bulk_and_cleanup(self):
        self.dev.read.side_effect = [b"CA", b"P2"]
        self.dev.write.side_effect = [4, 2]
        with linux_usb.connect() as link:
            self.usb.core.find.assert_called_once_with(find_all=True, idVendor=NAV7020.vid, idProduct=NAV7020.pid)
            self.usb.util.claim_interface.assert_called_once_with(self.dev, 0)
            link.write(b"CAP2")
            self.dev.write.assert_called_once_with(1, b"CAP2", timeout=NAV7020.timeout_ms)
            self.assertEqual(read_exact(link, 4), b"CAP2")
            self.dev.read.assert_called_with(129, 2, timeout=NAV7020.timeout_ms)
            with self.assertRaises(OSError):
                link.write(b"STOP")
            self.assertEqual(self.dev.write.call_count, 2)
        self.usb.util.dispose_resources.assert_called_once_with(self.dev)

    def test_wrong_serial_and_multiple_boards(self):
        for serials in ([], ["wrong"], [NAV7020.serial] * 2):
            self.usb.core.find.return_value = [Mock(serial_number=s) for s in serials]
            with self.assertRaises(OSError), linux_usb.connect():
                self.fail("unexpected device selection")
        self.usb.util.claim_interface.assert_not_called()
        self.assertEqual(self.usb.util.dispose_resources.call_count, 3)

    def test_invalid_descriptor_and_busy(self):
        self.endpoints[0].bmAttributes = 3
        with self.assertRaises(ValueError), linux_usb.connect():
            self.fail("invalid endpoint")
        self.usb.util.claim_interface.assert_not_called()
        self.endpoints[0].bmAttributes = 2
        self.usb.util.claim_interface.side_effect = OSError("busy")
        with self.assertRaises(OSError), linux_usb.connect():
            self.fail("busy")
        self.assertEqual(self.usb.util.dispose_resources.call_count, 2)

    def test_unreadable_candidate_does_not_hide_target(self):
        for exc in (PermissionError("denied"), ValueError("no langid")):
            bad = Mock()
            type(bad).serial_number = PropertyMock(side_effect=exc)
            for devices in ([bad, self.dev], [self.dev, bad]):
                self.usb.core.find.return_value = devices
                with linux_usb.connect() as link:
                    self.assertIs(link.device, self.dev)
            self.usb.core.find.return_value = [bad]
            with self.assertRaisesRegex(OSError, "udev") as caught, linux_usb.connect():
                self.fail("unreadable candidate")
            self.assertIs(caught.exception.__cause__, exc)
        self.assertEqual(self.usb.util.dispose_resources.call_count, 10)
