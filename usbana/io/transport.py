"""Framing shared by all ordered links. The backend owns connection lifetime."""
import struct

REQUEST = REPLY = struct.Struct("<4sIQ")


def read_exact(link, size):
    result = bytearray()
    while len(result) < size:
        part = link.read(size - len(result))
        if not part or len(part) > size - len(result):
            raise ValueError("invalid or interrupted upload")
        result.extend(part)
    return bytes(result)


def send_request(link, data):
    # One operation for message-oriented endpoints. A stream backend must
    # implement write-all internally, e.g. with socket.sendall.
    n = link.write(data)
    if n is not None and n != len(data):
        raise OSError("short request write")
