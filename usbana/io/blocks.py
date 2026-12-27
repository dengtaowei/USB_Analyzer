"""UBA1/UBA2 little-endian transport framing. Use equally for files and ordered streams."""
import struct
import zlib
from .pairs import expand_pair, pack_pair
from ..model import Capture, Packet, Notice, SPEEDS, FilteredSpan, PollSummary, HS, FS
from ..contract import BLOCK_SPEED_SHIFT, POLL_SLOTS, POLL_BYTES

HEADER = struct.Struct("<4sHHQQQIIQQII")
RECORD = struct.Struct("<QQBBHHH")
SPAN = struct.Struct("<QQQIIII")
POLL = struct.Struct("<IIQQII")
assert POLL.size == POLL_BYTES
BLOCK_SIZE = 65536
LAST = 1


def link_speed(flags):
    rate = flags >> BLOCK_SPEED_SHIFT
    if flags & ~(LAST | (3 << BLOCK_SPEED_SHIFT)) or rate not in SPEEDS.values():
        raise ValueError("invalid block flags or link speed")
    return rate


EVENTS = ("packet", "gap", "reset", "filtered", "truncated", "mark", "clock_loss")


def validate_span(seq, ticks, span, speed=0):
    if len(span.polls) > POLL_SLOTS or len({p.key for p in span.polls}) != len(span.polls):
        raise ValueError("invalid poll table")
    for key, count, start, end, lo, hi in span.polls:
        if (not 0 < key < 4096 or not key & 127 or not key & 1920 or
                (speed == FS and key & 2048) or not ticks <= start <= end < span.last_tick or
                count < 1 or (count == 1 and (start != end or lo or hi)) or
                (count > 1 and not (0 < lo <= hi <= end-start and
                                   lo*(count-1) <= end-start <= hi*(count-1)))):
            raise ValueError("invalid NAK poll summary")
    n = span.packets
    mask = int(span.sof > 0) | (int(span.lpm_nyet > 0) << 1 | int(bool(span.polls)) << 2)
    if (not seq or not n or span.last_seq != seq+n-1
            or span.last_tick-ticks < n-1
            or span.wire_bytes != 3*span.sof + 7*span.lpm_nyet + 4*span.nak_pairs
            or span.generation != 1 or span.reasons != mask):
        raise ValueError("invalid filtered interval")


def _encode(obj, version, rate=0):
    if isinstance(obj, Packet):
        if obj.original:
            raise ValueError("a sliced response needs its original token in a compact pair")
        if not obj.raw or obj.speed not in SPEEDS.values():
            raise ValueError("invalid packet")
        body, kind, speed, flags = obj.raw, 0, obj.speed, int(obj.rx_error)
    elif version == 2 and obj.reason == "filtered":
        if not isinstance(obj.detail, FilteredSpan):
            raise ValueError("missing filtered interval")
        validate_span(obj.seq, obj.ticks, obj.detail, rate)
        body, kind, speed, flags = SPAN.pack(*obj.detail[:7]), 3, 0, 0
        body += b"".join(POLL.pack(*p) for p in obj.detail.polls)
    else:
        if isinstance(obj.detail, FilteredSpan):
            raise ValueError("filtered intervals require UBA2")
        body, kind = obj.detail.encode("utf-8"), EVENTS.index(obj.reason)
        if not kind:
            raise ValueError("invalid notice")
        speed = flags = 0
    if len(body) + RECORD.size > BLOCK_SIZE - HEADER.size:
        raise ValueError("record cannot fit in one block")
    return RECORD.pack(obj.ticks, obj.seq, kind, speed, flags, len(body), 0) + body + bytes(-len(body) % 8)


def _entries(capture, version):
    previous = None
    for item in capture.records:
        if isinstance(item, Packet) and capture.speed and item.speed != capture.speed:
            raise ValueError("inconsistent capture speed")
        if isinstance(item, Packet) and (item.original or item.packed_nak):
            if not isinstance(previous, Packet) or version != 2 or capture.hz != 60000000:
                raise ValueError("compact pairs require an adjacent token and UBA2")
            if previous.speed != (capture.speed or HS):
                raise ValueError("declare capture speed for FS pairs")
            body = pack_pair(previous, item)
            head = RECORD.pack(previous.ticks, previous.seq, 7, 0, 0, len(body), 0)
            yield previous.seq, head+body+bytes(-len(body) % 8)
            previous = None
        else:
            if previous is not None:
                yield previous.seq, _encode(previous, version, capture.speed)
            previous = item
    if previous is not None:
        yield previous.seq, _encode(previous, version, capture.speed)


def blocks(capture, version=None):
    if version is None:
        version = capture.version
    if version not in (1, 2):
        raise ValueError("unknown UBA version")
    magic = b"UBA2" if version == 2 else b"UBA1"
    if capture.speed not in SPEEDS.values():
        raise ValueError("unknown capture speed")
    if capture.hz <= 0:
        raise ValueError("invalid timebase")
    buf = bytearray()
    index = count = first = last = 0

    def seal(flags):
        h = HEADER.pack(magic, version, HEADER.size, capture.run, index, capture.hz,
                        len(buf), count, first, last, flags | capture.speed << BLOCK_SPEED_SHIFT, 0)[:-4]
        return h + struct.pack("<I", zlib.crc32(buf, zlib.crc32(h))) + buf

    for seq, record in _entries(capture, version):
        if len(buf) + len(record) + HEADER.size > BLOCK_SIZE:
            yield seal(0)
            index += 1
            count = 0
            buf.clear()
        if not count:
            first = seq
        last = seq
        buf.extend(record)
        count += 1
    yield seal(LAST)


def _exact(stream, size):
    data = bytearray()
    while len(data) < size:
        part = stream.read(size - len(data))
        if not part:
            raise ValueError("truncated UBA block or missing LAST")
        data.extend(part)
    return bytes(data)


def decode_block(h, buf):
    """Validate a complete header/body pair from disk or an ordered link."""
    if len(h) != HEADER.size or len(buf) > BLOCK_SIZE-HEADER.size:
        raise ValueError("invalid UBA block size")
    magic, version, size, run, index, hz, length, count, first, last, flags, crc = HEADER.unpack(h)
    if ((magic, version) not in ((b"UBA1", 1), (b"UBA2", 2))
            or size != HEADER.size or length != len(buf) or not hz):
        raise ValueError("unsupported UBA header")
    rate = link_speed(flags)
    if zlib.crc32(buf, zlib.crc32(h[:-4])) != crc:
        raise ValueError("block %d CRC mismatch" % index)
    records, pos, entries, end_seq = [], 0, 0, 0
    while pos < len(buf):
        if len(buf) - pos < RECORD.size:
            raise ValueError("short record header")
        tick, seq, kind, speed, f, n, aux = RECORD.unpack_from(buf, pos)
        pos += RECORD.size
        end = pos + n
        padded = end + (-n % 8)
        if padded > len(buf) or any(buf[end:padded]) or aux or kind > 7:
            raise ValueError("invalid record")
        data = buf[pos:end]
        end_seq = seq
        entries += 1
        if kind == 7:
            if version != 2 or speed or f or hz != 60000000:
                raise ValueError("bad compact pair flags")
            records.extend(expand_pair(seq, tick, data, rate or HS))
        elif not kind:
            if not n or speed not in SPEEDS.values() or (rate and speed != rate) or f & ~1:
                raise ValueError("bad packet record")
            records.append(Packet(seq, tick, data, speed, bool(f)))
        else:
            if speed or f:
                raise ValueError("bad event flags")
            if version == 2 and kind == 3:
                if len(data)<SPAN.size or (len(data)-SPAN.size)%POLL.size:
                    raise ValueError("bad filtered interval size")
                polls = tuple(PollSummary(*v) for v in POLL.iter_unpack(data[SPAN.size:]))
                detail = FilteredSpan(*SPAN.unpack_from(data), polls=polls)
                validate_span(seq, tick, detail, rate)
                if detail.last_tick // hz != tick // hz:
                    raise ValueError("filtered interval crosses PL second")
            else:
                detail = data.decode("utf-8")
            records.append(Notice(seq, tick, EVENTS[kind], detail))
        pos = padded
    if count != entries or (count and (records[0].seq, end_seq) != (first, last)):
        raise ValueError("record directory mismatch")
    if not count and (not (flags & LAST) or first or last):
        raise ValueError("invalid empty block")
    return run, index, hz, flags, records, version


def _next(stream):
    h = _exact(stream, HEADER.size)
    length = HEADER.unpack(h)[6]
    if length > BLOCK_SIZE - HEADER.size:
        raise ValueError("oversized block")
    return decode_block(h, _exact(stream, length))


def read(stream):
    first = _next(stream)

    def items():
        expected = 0
        block = first
        while True:
            run, idx, hz, flags, records, version = block
            if link_speed(flags) != link_speed(first[3]):
                raise ValueError("link speed changed")
            if version != first[5]:
                raise ValueError("UBA version changed")
            if run != first[0] or hz != first[2] or idx < expected:
                raise ValueError("run, timebase or ordering changed")
            if idx > expected:
                yield Notice(records[0].seq if records else 0, records[0].ticks if records else 0,
                             "gap", "missing blocks %d..%d" % (expected, idx-1))
            yield from records
            if flags & LAST:
                return
            expected = idx + 1
            block = _next(stream)
    return Capture(first[0], first[2], items(), first[5], link_speed(first[3]))
