"""USB packet decoding and conservative Token association for direct FS/HS links."""
from ..model import Decoded, FS, HS, Notice
from ..contract import FS_TOK_MIN, FS_TOK_MAX, HS_TOK_MIN, HS_TOK_MAX

PID = "EXT OUT ACK DATA0 PING SOF NYET DATA2 SPLIT IN NAK DATA1 PRE_ERR SETUP STALL MDATA".split()
TOKENS = {"IN", "OUT", "SETUP", "PING"}
DATA = {"DATA0", "DATA1", "DATA2", "MDATA"}
HANDSHAKES = {"ACK", "NAK", "STALL", "NYET"}


def _crc16_table():
    for byte in range(256):
        crc = byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0xa001 if crc & 1 else 0)
        yield crc


CRC = tuple(_crc16_table())


def decode(packet, extended=False):
    raw = packet.raw
    if not raw:
        raise ValueError("empty packet")
    pid = raw[0] & 15
    if raw[0] >> 4 != pid ^ 15:
        return Decoded(packet, "BAD_PID", "BAD_PID")
    name = PID[pid] if not extended else ("LPM" if pid == 3 else "SUBPID_%X" % pid)
    if extended or name in TOKENS or name in ("SOF", "SPLIT", "EXT"):
        bits = 19 if name == "SPLIT" else 11
        if len(raw) != 1 + (bits + 5) // 8:
            return Decoded(packet, name, "BAD_LENGTH")
        value = int.from_bytes(raw[1:], "little")
        crc = 31
        for bit in range(bits):
            crc = (crc >> 1) ^ (0x14 if (crc ^ (value >> bit)) & 1 else 0)
        if crc ^ 31 != value >> bits:
            return Decoded(packet, name, "BAD_CRC5")
        base = Decoded(packet, name, "OK")
        if packet.rx_error:
            return base
        if name == "SOF":
            return base._replace(frame=value & 0x7ff)
        if name in TOKENS:
            return base._replace(token=name, token_seq=packet.seq,
                                 addr=value & 127, ep=(value >> 7) & 15)
        return base
    if name in DATA:
        if packet.original:
            return Decoded(packet, name, "PL_OK")
        if len(raw) < 3:
            return Decoded(packet, name, "BAD_LENGTH")
        payload = raw[1:-2]
        crc = 65535
        for b in payload:
            crc = (crc >> 8) ^ CRC[(crc ^ b) & 255]
        if crc ^ 65535 != int.from_bytes(raw[-2:], "little"):
            return Decoded(packet, name, "BAD_CRC16")
        return Decoded(packet, name, "OK", payload=None if packet.rx_error else payload)
    return Decoded(packet, name, "NONE" if len(raw) == 1 else "BAD_LENGTH")


class TokenTracker:
    """Annotate adjacent packets. A token link is not a successful transfer."""
    def __init__(self, hz):
        self.hz = hz
        self.reset()

    def reset(self):
        self.pending = None
        self.previous = None

    def feed(self, packet):
        if isinstance(packet, Notice):
            self.reset()
            return packet
        prev = self.previous
        if prev and (packet.seq != prev.packet.seq + 1 or
                     packet.speed != prev.packet.speed or packet.ticks < prev.packet.ticks):
            self.reset()
            prev = None
        ext = bool(prev and prev.pid == "EXT" and prev.good and
                   (packet.ticks - prev.packet.ticks) * 1000000 <= 2 * self.hz)
        decoded = decode(packet, ext)
        tok, self.pending = self.pending, None
        if decoded.token:
            self.pending = decoded
        elif tok and prev:
            # Conservative maximum from previous SOP. Includes previous packet
            # transmission and bit-stuffing. Do not join across long idle periods.
            rate = 480 if packet.speed == HS else 12
            bound_us = (10 * prev.packet.wire_size + rate - 1) // rate + (3 if rate == 480 else 20)
            adjacent = (packet.ticks - prev.packet.ticks) * 1000000 <= self.hz * bound_us
            after_token = prev is tok
            data = after_token and decoded.pid in DATA and tok.pid != "PING"
            handshake = ((after_token and tok.pid == "IN" and decoded.pid in ("NAK", "STALL")) or
                         (after_token and tok.pid == "PING" and decoded.pid in ("ACK", "NAK", "STALL")) or
                         (not after_token and prev.pid in DATA and decoded.pid in HANDSHAKES and
                          (tok.pid == "OUT" or decoded.pid == "ACK")))
            if adjacent and (data or handshake):
                dt = packet.ticks - prev.packet.ticks - (0 if after_token else prev.packet.wire_size)
                timed = ((packet.speed == FS and after_token and FS_TOK_MIN <= dt <= FS_TOK_MAX) or
                         (packet.speed == HS and (HS_TOK_MIN if after_token else 4) <= dt <= HS_TOK_MAX))
                inferred = prev.inferred or self.hz != 60000000 or not timed
                decoded = decoded._replace(token=tok.pid, token_seq=tok.packet.seq, inferred=inferred,
                                           addr=tok.addr, ep=tok.ep)
                if data and decoded.good:
                    self.pending = tok
        self.previous = decoded
        return decoded
