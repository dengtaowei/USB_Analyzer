"""Import legacy 60 MHz BRAM snapshots without modifying lab files."""
import struct
from ..model import Capture, Notice, Packet, UNKNOWN

WORD = struct.Struct("<II")


def read(stream, speed=UNKNOWN, run=1):
    return Capture(run, 60000000, _records(stream, speed))


def _records(stream, speed):
    seq, previous, ticks, start, raw, error = 1, None, 0, 0, bytearray(), False
    while True:
        word = stream.read(WORD.size)
        if not word:
            break
        if len(word) != WORD.size:
            yield Notice(seq, ticks, "truncated", "incomplete UAN1 word")
            return
        flags, stamp = WORD.unpack(word)
        if previous is not None:
            ticks += (stamp - previous) & 0xffffffff
        previous = stamp
        if flags & ~0x7ff or flags & 0x300 == 0x300:
            raise ValueError("invalid BRAM flags at packet %d" % seq)
        if flags & 0x100:
            if raw:
                raise ValueError("missing EOP at packet %d" % seq)
            start = ticks
        elif not raw:
            raise ValueError("missing SOP at packet %d" % seq)
        error |= bool(flags & 0x400)
        if flags & 0x200:
            yield Packet(seq, start, bytes(raw), speed, error)
            seq += 1
            raw.clear()
            error = False
        else:
            raw.append(flags & 255)
            if len(raw) > 65535:
                raise ValueError("legacy packet beyond record capacity")
    if raw:
        yield Notice(seq, start, "truncated", "no end marker, %d bytes" % len(raw))
