"""UBA2 compact token-response codec. USB semantics stay outside block framing."""
import struct
from ..core.usb import decode
from ..model import Packet, FS, HS
from ..contract import FS_TOK_MIN, FS_TOK_MAX, HS_TOK_MIN, HS_TOK_MAX


def valid_delay(speed, delay):
    return ((speed == FS and FS_TOK_MIN <= delay <= FS_TOK_MAX) or
            (speed == HS and HS_TOK_MIN <= delay <= HS_TOK_MAX))


def poll_target(token):
    """Address and PING flag of a validated compact IN/PING token."""
    return token.raw[1] & 127, token.raw[0] == 0xb4


def expand_pair(seq, tick, data, speed=HS):
    if len(data) not in (7, 35) or not 0 < seq < 2**64-2:
        raise ValueError("bad compact pair length or sequence")
    tok, resp, delay, size = struct.unpack_from("<3sBBH", data)
    token = Packet(seq, tick, tok, speed)
    event = decode(token)
    if not event.good or not valid_delay(speed, delay) or tick+delay >= 2**48:
        raise ValueError("bad compact token or time")
    if len(data) == 7:
        if resp != 0x5a or size != 1 or not (event.pid == "IN" or (speed == HS and event.pid == "PING")):
            raise ValueError("bad compact NAK")
        return token, Packet(seq+1, tick+delay, bytes([resp]), speed, packed_nak=True)
    if (resp not in (0xc3, 0x4b, 0x87, 0x0f) or not 67 <= size <= 1027
            or event.pid not in ("IN", "OUT") or not event.ep or not event.addr):
        raise ValueError("bad compact DATA")
    return token, Packet(seq+1, tick+delay, bytes([resp])+data[7:21], speed,
                         original=size, suffix=data[21:])


def pack_pair(token, response):
    if not isinstance(token, Packet) or not response.raw:
        raise ValueError("compact pairs require an adjacent token")
    speed = token.speed
    delay = response.ticks - token.ticks
    if not valid_delay(speed, delay) or not 1 <= response.wire_size <= 1027:
        raise ValueError("invalid compact pair delay or size")
    body = struct.pack("<3sBBH", token.raw, response.raw[0], delay,
                       response.wire_size) + response.raw[1:] + response.suffix
    if expand_pair(token.seq, token.ticks, body, speed) != (token, response):
        raise ValueError("inconsistent compact pair")
    return body
