"""UBA2 compact token-response codec. USB semantics stay outside block framing."""
import struct
from ..core.usb import decode
from ..model import Packet


def expand_pair(seq, tick, data):
    if len(data) not in (7, 35) or not 0 < seq < 2**64-2:
        raise ValueError("bad compact pair length or sequence")
    tok, resp, delay, size = struct.unpack_from("<3sBBH", data)
    token = Packet(seq, tick, tok, 2)
    event = decode(token)
    if not event.good or not 8 <= delay <= 64 or tick+delay >= 2**48:
        raise ValueError("bad compact token or time")
    if len(data) == 7:
        if resp != 0x5a or size != 1 or event.pid not in ("IN", "PING"):
            raise ValueError("bad compact NAK")
        return token, Packet(seq+1, tick+delay, bytes([resp]), 2, packed_nak=True)
    if (resp not in (0xc3, 0x4b, 0x87, 0x0f) or not 67 <= size <= 1027
            or event.pid not in ("IN", "OUT") or not event.ep or not event.addr):
        raise ValueError("bad compact DATA")
    return token, Packet(seq+1, tick+delay, bytes([resp])+data[7:21], 2,
                         original=size, suffix=data[21:])


def pack_pair(token, response):
    if not isinstance(token, Packet) or not response.raw:
        raise ValueError("compact pairs require an adjacent token")
    delay = response.ticks - token.ticks
    if not 8 <= delay <= 64 or not 1 <= response.wire_size <= 1027:
        raise ValueError("invalid compact pair delay or size")
    body = struct.pack("<3sBBH", token.raw, response.raw[0], delay,
                       response.wire_size) + response.raw[1:] + response.suffix
    if expand_pair(token.seq, token.ticks, body) != (token, response):
        raise ValueError("inconsistent compact pair")
    return body
