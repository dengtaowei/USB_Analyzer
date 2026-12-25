"""Windows-only PS USB0 backend. Standard WinUSB API, no driver installer."""
import ctypes as c
import os
from contextlib import contextmanager
from uuid import UUID

GUID = "4eb65f27-7d29-4556-a719-959fb0c81ef6"
USB_DEVICE = "a5dcbf10-6530-11d2-901f-00c04fb951ed"
INSTANCE = "usb#vid_1d6b&pid_0105#nav7020uba01#"
P, U, B, W = c.c_void_p, c.c_uint32, c.c_ubyte, c.c_wchar_p


def _fn(lib, name, restype, *args):
    fn = getattr(lib, name)
    fn.argtypes, fn.restype = args, restype
    return fn


def _check(ok):
    if not ok:
        raise c.WinError(c.get_last_error())


def _paths(guid):
    cfg = c.WinDLL("cfgmgr32", use_last_error=True)
    g = c.create_string_buffer(UUID(guid).bytes_le)
    n = U()
    size = _fn(cfg, "CM_Get_Device_Interface_List_SizeW", U, P, P, W, U)
    enum = _fn(cfg, "CM_Get_Device_Interface_ListW", U, P, W, P, U, U)
    status = size(c.byref(n), g, None, 0)
    if status:
        raise OSError("CM list size failed %x" % status)
    buf = c.create_unicode_buffer(n.value)
    status = enum(g, None, buf, n, 0)
    if status:
        raise OSError("CM list failed %x" % status)
    return [p for p in buf[:].split("\0") if INSTANCE in p.lower()]


class _Pipe(c.Structure):
    _fields_ = [("type", U), ("address", B), ("maxpacket", c.c_uint16), ("interval", B)]


class Link:
    def __init__(self, api, handle):
        query = _fn(api, "WinUsb_QueryPipe", c.c_int, P, B, B, P)
        policy = _fn(api, "WinUsb_SetPipePolicy", c.c_int, P, B, U, U, P)
        self._read = _fn(api, "WinUsb_ReadPipe", c.c_int, P, B, P, U, P, P)
        self._write = _fn(api, "WinUsb_WritePipe", c.c_int, P, B, P, U, P, P)
        self._h = handle
        self.pipes = {}
        for idx in range(2):
            pipe = _Pipe()
            _check(query(handle, 0, idx, c.byref(pipe)))
            if pipe.type != 2 or pipe.maxpacket not in (64, 512):
                raise ValueError("expected FS/HS bulk endpoint")
            timeout = U(5000)
            _check(policy(handle, pipe.address, 3, 4, c.byref(timeout)))
            self.pipes[pipe.address & 0x80] = pipe.address
            self.maxpacket = pipe.maxpacket
        if len(self.pipes) != 2:
            raise ValueError("need one IN and one OUT")

    def read(self, size):
        buf, n = c.create_string_buffer(size), U()
        _check(self._read(self._h, self.pipes[128], buf, size, c.byref(n), None))
        return buf.raw[:n.value]

    def write(self, data):
        n = U()
        _check(self._write(self._h, self.pipes[0], data, len(data), c.byref(n), None))
        if n.value != len(data):
            raise OSError("short USB request")


@contextmanager
def connect():
    if os.name != "nt":
        raise OSError("PS USB0 WinUSB backend requires Windows")
    paths = _paths(GUID) or _paths(USB_DEVICE)
    if len(paths) != 1:
        raise OSError("expected one Navigator PS USB0 (NAV7020UBA01), found %d" % len(paths))
    kernel = c.WinDLL("kernel32", use_last_error=True)
    api = c.WinDLL("winusb", use_last_error=True)
    create = _fn(kernel, "CreateFileW", P, W, U, U, P, U, U, P)
    close = _fn(kernel, "CloseHandle", U, P)
    init = _fn(api, "WinUsb_Initialize", c.c_int, P, P)
    free = _fn(api, "WinUsb_Free", c.c_int, P)
    file = create(paths[0], 0xc0000000, 3, None, 3, 0x40000000, None)
    _check(file != P(-1).value)
    handle = P()
    try:
        _check(init(file, c.byref(handle)))
        try:
            yield Link(api, handle)
        finally:
            free(handle)
    finally:
        close(file)
