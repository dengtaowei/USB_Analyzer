"""Bounded live recording. Keep CRC-verified blocks in a partial file on failure."""
import os
import time
import zlib
from contextlib import ExitStack
from . import blocks
from .pairs import poll_target
from .commands import plan
from ..core.trigger import TriggerTracker
from ..hardware import BANK_BYTES, EDIT_OFFSET, effects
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


def record(link, target, run, ms, test=False, observer=None, profile=None, bank=None, updates=None, speed="hs",
           *, allow_test_gaps=False):
    """Only dedicated pressure tests can opt into clock-verified TST1 losses."""
    if allow_test_gaps and not test:
        raise ValueError("allow_test_gaps requires TST1")
    capture = plan(run, ms, test, profile, bank, speed)
    v2 = capture.version[1] == 2
    allowed = capture.effects
    summarized = 0
    trigger = TriggerTracker(capture.version[1], allowed.triggers, allowed.watch, capture.response)
    if target.exists():
        raise FileExistsError(str(target))
    temp = target.with_name(target.name + ".partial")
    capture.negotiate(link)
    index = total = 0
    packets = gaps = missing = filtered = sof = lpm = ranges = 0
    sliced = omitted = compact = 0
    expected, prev, prev_ack = 1, None, 0

    def account(r):
        nonlocal summarized
        nonlocal expected, prev, packets, gaps, missing, filtered, sof, lpm, ranges
        nonlocal sliced, omitted, compact, prev_ack
        if r.seq != expected:
            raise ValueError("undeclared sequence change at %d" % expected)
        if trigger.feed(r, expected, prev):
            return
        if isinstance(r, Packet):
            if (r.original and not allowed.sliced) or (r.packed_nak and not allowed.packed_nak):
                raise ValueError("unexpected FILTER response")
            compact += int(r.packed_nak)
            if r.original:
                sliced += 1
                omitted += r.omitted_payload
            if prev is not None and r.ticks < prev:
                raise ValueError("timestamp went backwards at %d" % expected)
            if test and (r.raw != b"\xd2" or r.rx_error or
                         (prev is not None and r.ticks - prev != 256 * (expected - prev_ack))):
                raise ValueError("test stream mismatch at %d" % expected)
            if test:
                prev_ack = expected
            if r.speed != (1 if speed=="fs" else 2):
                raise ValueError("packet speed differs from selected PHY")
            packets += 1
            expected += 1
            prev = r.ticks
        elif r.reason == "mark" and trigger.pending:
            return
        elif r.reason == "gap":
            if test and (not allow_test_gaps or prev is None):
                raise ValueError("unexpected test stream gap at %d" % expected)
            lost = gap_length(r)
            expected += lost
            missing += lost
            gaps += 1
        elif v2 and isinstance(r.detail, FilteredSpan):
            span = r.detail
            allowed.validate_span(r.ticks, span)
            if prev is not None and r.ticks < prev:
                raise ValueError("filtered interval out of order")
            prev = span.last_tick
            expected = span.last_seq + 1
            filtered += span.packets
            summarized += span.nak_pairs
            sof += span.sof
            lpm += span.lpm_nyet
            ranges += 1
        else:
            raise ValueError("unexpected live event")

    with temp.open("xb+") as stream, ExitStack() as stack:
        if observer is not None:
            observers = observer if isinstance(observer, tuple) else (observer,)
            for item in observers:
                stack.enter_context(item.follow(temp, v2=v2))
        start = time.monotonic()
        send_request(link, capture.request)
        while True:
            if time.monotonic() - start > ms / 1000 + 20:
                raise ValueError("no final DMA block before deadline")
            if updates is not None:
                edit = updates()
                if edit is not None:
                    if not bank or len(edit)!=BANK_BYTES or edit[:EDIT_OFFSET]!=bank[:EDIT_OFFSET] or effects(edit).watch!=allowed.watch:
                        raise ValueError("only watch steps can change during capture")
                    send_request(link, REQUEST.pack(b"EDIT",ms,run)+edit)
            n = capture.block_length(link)
            if n == 0:
                continue  # heartbeat on an idle bus
            if not blocks.HEADER.size <= n <= blocks.BLOCK_SIZE or n % 8:
                raise ValueError("invalid DMA block length")
            buf = _exact(link, n)
            h = blocks.HEADER.unpack_from(buf)
            if (h[:6] != capture.version + (64, run, index, 60000000)
                    or h[6] != n - 64 or blocks.link_speed(h[-2]) not in ((1,) if speed=="fs" else (0,2))
                    or (not v2 and zlib.crc32(buf[64:], zlib.crc32(buf[:60])) != h[-1])):
                raise ValueError("bad framing, sequence or CRC at DMA block %d" % index)
            # For a long capture validate incrementally, with no second disk pass.
            if v2:
                records = blocks.decode_block(buf[:64], buf[64:])[4]
                for i, r in enumerate(records):
                    account(r)
                    if isinstance(r, Packet) and r.packed_nak:
                        # expand_pair guarantees an adjacent, validated token in this block.
                        address, ping = poll_target(records[i-1])
                        allowed.validate_poll(address, ping)
            stream.write(buf)
            if observer is not None:
                stream.flush()
            total += n
            index += 1
            if h[-2] & blocks.LAST:
                break
        seconds = time.monotonic() - start
        if not v2:
            stream.seek(0)
            for r in blocks.read(stream).records:
                account(r)
        trigger.finish()
        if test and not packets:
            raise ValueError("empty test stream")
        if test and prev_ack != expected - 1:
            raise ValueError("unverified trailing test stream gap")
    if os.name == "nt":
        os.rename(str(temp), str(target))
    else:
        os.link(str(temp), str(target))
        temp.unlink()
    result = dict(run=run, speed=speed, source="selftest" if test else "J4", blocks=index, bytes=total,
                packets=packets, gap_events=gaps, dropped_packets=missing,
                capture_ms=ms, transfer_s=round(seconds, 4))
    if v2:
        result.update(profile=capture.profile, filtered_packets=filtered, filtered_spans=ranges,
                      sof_folded=sof, lpm_nyet_groups_folded=lpm, summarized_nak_pairs=summarized,
                      accounted_packets=packets+filtered+missing+trigger.metadata.get("stats_only_packets",0),
                      sliced_packets=sliced, omitted_payload_bytes=omitted,
                      packed_nak_pairs=compact, hardware=capture.request[REQUEST.size:].hex())
    result.update(trigger.metadata)
    if trigger.event:
        result["trigger"] = trigger.event
    return result
