"""Bounded live recording. Keep CRC-verified blocks in a partial file on failure."""
import os
import time
import zlib
from contextlib import ExitStack
from . import blocks
from .transport import read_exact as _exact, send_request, REQUEST, REPLY
from ..model import Packet, FilteredSpan, gap_length


class Tail:
    """Read a growing file, retrying temporary EOF until the producer exits."""
    def __init__(self, stream, done, on_wait=None):
        self.stream, self.done, self.on_wait = stream, done, on_wait

    def read(self, n):
        while True:
            part = self.stream.read(n)
            if part:
                return part
            if self.on_wait:
                self.on_wait()
            if self.done.wait(0.02):
                return self.stream.read(n)


def record(link, target, run, ms, test=False, observer=None, profile="raw"):
    if profile not in ("raw", "idle") or (test and profile != "raw"):
        raise ValueError("choose raw or idle, selftest requires raw")
    idle = profile == "idle"
    limit = 43200000 if idle else 3600000
    if not 0 < run < 2**64 or not 100 <= ms <= limit:
        raise ValueError("need a positive run ID and 100..%d ms" % limit)
    if target.exists():
        raise FileExistsError(str(target))
    temp = target.with_name(target.name + ".partial")
    if idle:
        send_request(link, REQUEST.pack(b"CAP2", 0, 0))
        tag, err, caps = REPLY.unpack(_exact(link, REPLY.size))
        if tag != b"CAP2" or err or not (caps & 1):
            raise ValueError("board does not support REC2 idle filtering")
    index = total = 0
    version = (b"UBA2", 2) if idle else (b"UBA1", 1)
    packets = gaps = missing = filtered = sof = lpm = ranges = 0
    expected, prev = 1, None

    def account(r):
        nonlocal expected, prev, packets, gaps, missing, filtered, sof, lpm, ranges
        if r.seq != expected:
            raise ValueError("undeclared sequence change at %d" % expected)
        if isinstance(r, Packet):
            if prev is not None and r.ticks < prev:
                raise ValueError("timestamp went backwards at %d" % expected)
            if test and (r.raw != b"\xd2" or r.rx_error or
                         (prev is not None and r.ticks - prev != 256)):
                raise ValueError("test stream mismatch at %d" % expected)
            packets += 1
            expected += 1
            prev = r.ticks
        elif r.reason == "gap":
            lost = gap_length(r)
            expected += lost
            missing += lost
            gaps += 1
        elif idle and isinstance(r.detail, FilteredSpan):
            span = r.detail
            if prev is not None and r.ticks < prev:
                raise ValueError("filtered interval out of order")
            prev = span.last_tick
            expected = span.last_seq + 1
            filtered += span.packets
            sof += span.sof
            lpm += span.lpm_nyet
            ranges += 1
        else:
            raise ValueError("unexpected live event")

    with temp.open("xb+") as stream, ExitStack() as stack:
        if observer is not None:
            observers = observer if isinstance(observer, tuple) else (observer,)
            for item in observers:
                stack.enter_context(item.follow(temp, idle=idle))
        start = time.monotonic()
        send_request(link, REQUEST.pack(b"TST1" if test else b"REC2" if idle else b"REC1", ms, run))
        while True:
            if time.monotonic() - start > ms / 1000 + 20:
                raise ValueError("no final DMA block before deadline")
            tag, err, n = REPLY.unpack(_exact(link, REPLY.size))
            if tag != (b"BLK2" if idle else b"BLK1") or err:
                raise ValueError("DMA response %r, board errno %d" % (tag, err))
            if n == 0:
                continue  # heartbeat on an idle bus
            if not blocks.HEADER.size <= n <= blocks.BLOCK_SIZE or n % 8:
                raise ValueError("invalid DMA block length")
            buf = _exact(link, n)
            h = blocks.HEADER.unpack_from(buf)
            if (h[:6] != version + (64, run, index, 60000000)
                    or h[6] != n - 64 or h[-2] & ~blocks.LAST
                    or (not idle and zlib.crc32(buf[64:], zlib.crc32(buf[:60])) != h[-1])):
                raise ValueError("bad framing, sequence or CRC at DMA block %d" % index)
            # For a long capture validate incrementally, with no second disk pass.
            if idle:
                for r in blocks.decode_block(buf[:64], buf[64:])[4]:
                    account(r)
            stream.write(buf)
            if observer is not None:
                stream.flush()
            total += n
            index += 1
            if h[-2] & blocks.LAST:
                break
        seconds = time.monotonic() - start
        if not idle:
            stream.seek(0)
            for r in blocks.read(stream).records:
                account(r)
        if test and not packets:
            raise ValueError("empty test stream")
    if os.name == "nt":
        os.rename(str(temp), str(target))
    else:
        os.link(str(temp), str(target))
        temp.unlink()
    result = dict(run=run, source="selftest" if test else "J4", blocks=index, bytes=total,
                packets=packets, gap_events=gaps, dropped_packets=missing,
                capture_ms=ms, transfer_s=round(seconds, 4))
    if idle:
        result.update(profile=profile, filtered_packets=filtered, filtered_spans=ranges,
                      sof_folded=sof, lpm_nyet_groups_folded=lpm,
                      accounted_packets=packets+filtered+missing)
    return result
