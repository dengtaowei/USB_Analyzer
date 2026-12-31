"""Per-user Qt channel. One bounded JSON request and reply per connection."""
import glob
import json
import os
import posixpath
import socket
import sys
import time

# Longest Qt workspace action is 180 s. Allow time for the two screenshots.
REPLY_TIMEOUT = 190
MAX_REPLY = 48 * 1024 * 1024


def endpoint(pid):
    name = "UsbScope-UI-%s" % pid
    if not sys.platform.startswith("linux"):
        return r"\\.\pipe\%s" % name
    runtime = os.environ.get("XDG_RUNTIME_DIR")
    if not runtime:
        import pwd
        import tempfile
        runtime = os.path.join(tempfile.gettempdir(), "runtime-" + pwd.getpwuid(os.getuid()).pw_name)
    return posixpath.join(runtime, name)


def _listening(path):
    # Unix socket files can outlive the process. Never unlink another PID's file.
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as client:
        client.settimeout(0.5)
        try:
            client.connect(path)
        except (FileNotFoundError, ConnectionRefusedError):
            return False
        return True


def discover():
    ids = set()
    for path in glob.glob(endpoint("*")):
        pid = path.rsplit("-", 1)[-1]
        if not pid.isdigit():
            continue
        if sys.platform.startswith("linux") and not _listening(path):
            continue
        ids.add(int(pid))
    if len(ids) != 1:
        raise ValueError("Enable AI in one USB Scope window, or select it with --pid.")
    return ids.pop()


def _reply(read):
    data = bytearray()
    while not data.endswith(b"\n"):
        chunk = read(65536)
        if not chunk:
            raise OSError("Disconnected. Check the AI toggle and observe again.")
        data.extend(chunk)
        if len(data) > MAX_REPLY:
            raise ValueError("Window response too large")
    return json.loads(data)


def _remaining(deadline):
    left = deadline - time.monotonic()
    if left <= 0:
        raise TimeoutError("No UI reply. Observe the window before retrying the action.")
    return left


def _pipe_available(pipe):
    # Only request bytes already queued by the server. A synchronous ReadFile
    # on an empty named pipe otherwise has no application-level time limit.
    import ctypes
    import msvcrt
    handle = ctypes.c_void_p(msvcrt.get_osfhandle(pipe.fileno()))
    available = ctypes.c_ulong()
    if not ctypes.windll.kernel32.PeekNamedPipe(handle, None, 0, None, ctypes.byref(available), None):
        raise ctypes.WinError()
    return available.value


def _pipe_read(pipe, size, deadline):
    while True:
        left = _remaining(deadline)
        available = _pipe_available(pipe)
        if available:
            return pipe.read(min(size, available))
        time.sleep(min(left, .02))


def exchange(pid, request):
    wire = (json.dumps(request, ensure_ascii=False) + "\n").encode("utf-8")
    if len(wire) > 160 * 1024:
        raise ValueError("Request too large")
    if sys.platform.startswith("linux"):
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as client:
            client.settimeout(REPLY_TIMEOUT)
            client.connect(endpoint(pid))
            client.sendall(wire)
            deadline = time.monotonic() + REPLY_TIMEOUT
            def receive(size):
                client.settimeout(_remaining(deadline))
                return client.recv(size)
            try:
                return _reply(receive)
            except socket.timeout as error:
                raise TimeoutError("No UI reply. Observe the window before retrying the action.") from error
    with open(endpoint(pid), "r+b", buffering=0) as pipe:
        if pipe.write(wire) != len(wire):
            raise OSError("Short command write")
        deadline = time.monotonic() + REPLY_TIMEOUT
        return _reply(lambda n: _pipe_read(pipe, n, deadline))
