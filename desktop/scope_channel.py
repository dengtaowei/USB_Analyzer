"""Per-user Qt channel. One bounded JSON request and reply per connection."""
import glob
import json
import os
import posixpath
import socket
import sys

# Qt allows up to 120 s for a query or replay. Match Invoke-UsbScope.ps1.
REPLY_TIMEOUT = 130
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


def exchange(pid, request):
    wire = (json.dumps(request, ensure_ascii=False) + "\n").encode("utf-8")
    if len(wire) > 160 * 1024:
        raise ValueError("Request too large")
    if sys.platform.startswith("linux"):
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as client:
            client.settimeout(REPLY_TIMEOUT)
            client.connect(endpoint(pid))
            client.sendall(wire)
            return _reply(client.recv)
    with open(endpoint(pid), "r+b", buffering=0) as pipe:
        if pipe.write(wire) != len(wire):
            raise OSError("Short command write")
        return _reply(pipe.read)
