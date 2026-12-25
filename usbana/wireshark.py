"""Live USBLL view in its own process. Only the recorder owns the USB link."""
from contextlib import contextmanager
import multiprocessing
import os
from pathlib import Path
import shutil
import subprocess
import sys
import uuid

from .io import blocks, pcapng
from .io.live import Tail
from .model import Packet

HZ = 60000000  # REC1 and REC2 live timebase


def _executable():
    if os.name == "nt":
        for var in ("ProgramW6432", "ProgramFiles", "ProgramFiles(x86)"):
            if os.environ.get(var):
                exe = Path(os.environ[var]) / "Wireshark" / "Wireshark.exe"
                if exe.is_file():
                    return str(exe)
    exe = shutil.which("wireshark")
    if not exe:
        raise FileNotFoundError("Install Wireshark or put it on PATH")
    return exe


@contextmanager
def _output(command):
    if os.name != "nt":
        proc = subprocess.Popen(command + ["-"], stdin=subprocess.PIPE)
        with proc.stdin as out:
            yield out
        return

    # The GUI's dumpcap reads a local byte-mode pipe. Its blocking calls are
    # isolated in this process, including waiting for the reader to connect.
    import ctypes as c
    import msvcrt
    api = c.WinDLL("kernel32", use_last_error=True)
    h, u = c.c_void_p, c.c_uint32
    api.CreateNamedPipeW.argtypes = [c.c_wchar_p, u, u, u, u, u, u, h]
    api.CreateNamedPipeW.restype = h
    api.ConnectNamedPipe.argtypes = [h, h]
    api.CloseHandle.argtypes = api.FlushFileBuffers.argtypes = [h]
    name = "\\\\.\\pipe\\usbana-" + uuid.uuid4().hex
    # First instance, outbound only, reject remote clients.
    handle = api.CreateNamedPipeW(name, 0x80002, 8, 1, 262144, 0, 0, None)
    if handle == h(-1).value:
        raise c.WinError(c.get_last_error())
    try:
        proc = subprocess.Popen(command + [name])
        if not api.ConnectNamedPipe(handle, None) and c.get_last_error() != 535:
            raise c.WinError(c.get_last_error())  # 535 means already connected
        fd = msvcrt.open_osfhandle(handle, os.O_BINARY | os.O_WRONLY)
    except BaseException:
        api.CloseHandle(handle)
        raise
    with os.fdopen(fd, "wb", buffering=65536) as out:
        yield out
        out.flush()
        if not api.FlushFileBuffers(handle):
            raise c.WinError(c.get_last_error())


def forward(capture, writer, include_sof=False):
    sent = skipped = 0
    for record in capture.records:
        if not isinstance(record, Packet):
            continue
        # Match the complete PID, never a low nibble or a payload byte.
        if not include_sof and record.raw[0] == 0xa5:
            skipped += 1
            continue
        writer.write(record)
        sent += 1
    return {"sent": sent, "sof_skipped": skipped}


def _worker(path, done, status, command, include_sof):
    try:
        with path.open("rb", buffering=0) as raw, _output(command) as out:
            writer = pcapng.Writer(out, HZ)
            out.flush()
            status.send("ready")
            capture = blocks.read(Tail(raw, done, out.flush))
            if capture.hz != HZ:
                raise ValueError("unexpected live timebase")
            result = forward(capture, writer, include_sof)
        status.send(result)
    except Exception as exc:
        status.send({"error": str(exc)})
    finally:
        status.close()


class Wireshark:
    def __init__(self, include_sof=False, command=None):
        self.command = command or [_executable(), "-k", "-S", "-i"]
        self.include_sof = include_sof
        self.result = None

    @contextmanager
    def follow(self, path, idle=False):
        ctx = multiprocessing.get_context("spawn")
        done = ctx.Event()
        rx, tx = ctx.Pipe(duplex=False)
        process = ctx.Process(target=_worker, args=(path, done, tx, self.command, self.include_sof))
        process.start()
        tx.close()
        try:
            if not rx.poll(25):
                raise OSError("Wireshark did not connect within 25 seconds")
            try:
                ready = rx.recv()
            except EOFError as exc:
                raise OSError("Wireshark worker stopped during startup") from exc
            if ready != "ready":
                raise OSError(ready["error"])
            print("Wireshark connected. Starting capture.", file=sys.stderr, flush=True)
            yield
            done.set()
            process.join(10)
            if process.is_alive():
                self.result = {"error": "Wireshark fell behind. Replay the saved archive."}
            else:
                try:
                    self.result = rx.recv()
                except EOFError:
                    self.result = {"error": "Wireshark worker stopped unexpectedly"}
        finally:
            done.set()
            if process.is_alive():
                process.terminate()
            process.join()
            rx.close()
