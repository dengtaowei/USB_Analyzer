"""Offline decision model for the HS idle classifier. No board writes or USB I/O."""
import argparse
from collections import Counter, deque
from contextlib import ExitStack
import json
from pathlib import Path

from usbana.core.usb import decode
from usbana.io import blocks
from usbana.model import HS, Notice

HZ = 60000000
KEEP, SOF, LPM_NYET = range(3)


class IdlePolicy:
    """One decision releases 0..3 consecutive packet descriptors in FIFO order."""

    def __init__(self, sof=True, lpm=True):
        self.sof, self.lpm = sof, lpm
        self.reset()

    def reset(self):
        self.previous_sof = None
        self.phase = None
        self.last_key = None
        self.pending = []

    def fence(self):
        count = len(self.pending)
        self.reset()
        return count, KEEP

    def step(self, p):
        if p is None:
            return self.fence()
        raw = p.raw
        if not (self.sof or self.lpm) or p.rx_error or p.speed != HS:
            return self.fence()[0] + 1, KEEP

        if self.pending:
            delta = p.ticks - self.pending[-1].ticks
            if len(self.pending) == 1:
                # SubPID 0xc3 must be decoded as a token here, never as DATA0.
                if (16 <= delta <= 32 and len(raw) == 3 and raw[0] == 0xc3
                        and int.from_bytes(raw[1:], "little") & 0x60f == 1
                        and decode(p, extended=True).good):
                    self.pending.append(p)
                    return 0, KEEP
            elif raw == b"\x96" and 16 <= delta <= 36:
                key = tuple(q.raw for q in self.pending)
                self.pending = []
                repeat = self.lpm and key == self.last_key
                self.last_key = key
                return 3, LPM_NYET if repeat else KEEP
            return self.fence()[0] + 1, KEEP

        if raw[0] == 0xf0:
            if (len(raw) == 3 and decode(p).good
                    and 0 < (int.from_bytes(raw[1:], "little") & 0x7ff) < 128):
                self.pending.append(p)
                return 0, KEEP
            self.reset()
        elif raw[0] == 0xa5 and self.sof:
            frame = decode(p).frame
            if frame is None:
                self.reset()
                return 1, KEEP
            prev = self.previous_sof
            self.previous_sof = (p.ticks, frame)
            if prev and abs(p.ticks - prev[0] - 7500) <= 32:
                change = (frame - prev[1]) % 2048
                if self.phase is None and change == 1:
                    self.phase = 0
                    return 1, KEEP
                if self.phase is not None and change == int(self.phase == 7):
                    self.phase = (self.phase + 1) % 8
                    return 1, SOF
            self.phase = self.last_key = None
        return 1, KEEP


def decisions(records, policy, vectors=None):
    """Each yield is (action, tuple of original packets), or an unmodified Notice."""
    waiting = deque()
    last = None

    def issue(p):
        if p is not None:
            waiting.append(p)
        count, action = policy.step(p)
        if vectors is not None:
            prefix = int.from_bytes(p.raw[:3], "little") if p else 0
            vectors.write("%x %x %x %x %x %x %x %x %x\n" % (
                int(p is None), int(p is not None), int(p is not None and
                (p.rx_error or p.speed != HS)), p.ticks if p else 0,
                len(p.raw) if p else 0, prefix, policy.sof + 2 * policy.lpm, count, action))
        if count:
            yield action, tuple(waiting.popleft() for _ in range(count))

    yield from issue(None)
    for p in records:
        if isinstance(p, Notice):
            if p.reason == "filtered":
                raise ValueError("retention estimates require original packets, not filtered intervals")
            yield from issue(None)
            yield p
            last = None
            continue
        if last is not None:
            if p.ticks < last.ticks or p.seq <= last.seq:
                raise ValueError("non-monotonic input")
            if p.seq != last.seq + 1:
                yield from issue(None)
                yield Notice(last.seq + 1, p.ticks, "gap",
                             "undeclared sequence gap before packet %d" % p.seq)
            elif (p.ticks // HZ != last.ticks // HZ
                  or (waiting and p.ticks - last.ticks > 120)):
                yield from issue(None)
        yield from issue(p)
        last = p
    yield from issue(None)
    assert not waiting


def estimate(capture, policy, vectors=None):
    if capture.hz != HZ:
        raise ValueError("this classifier requires a 60 MHz capture")
    stats = Counter()
    notices = Counter()
    previous = 0
    for event in decisions(capture.records, policy, vectors):
        if isinstance(event, Notice):
            notices[event.reason] += 1
            previous = 0
            continue
        action, packets = event
        n = len(packets)
        span = sum(24 + ((len(p.raw)+7) & ~7) for p in packets)
        stats["observed"] += n
        stats["original_body_bytes"] += span
        if action == KEEP:
            stats["kept"] += n
            stats["kept_body_bytes"] += span
            stats["setup_kept"] += sum(p.raw[0] == 0x2d for p in packets)
            if n == 3 and packets[-1].raw == b"\xd2":
                stats["lpm_ack_candidates_kept"] += 1
            previous = 0
        else:
            stats["filtered"] += n
            stats["sof_folded" if action == SOF else "lpm_nyet_groups_folded"] += 1
            if packets[0].seq != previous + 1 or previous == 0:
                stats["filtered_spans"] += 1
            previous = packets[-1].seq
    assert stats["observed"] == stats["kept"] + stats["filtered"]
    assert stats["filtered"] == stats["sof_folded"] + 3*stats["lpm_nyet_groups_folded"]
    result = {k: stats[k] for k in ("observed", "kept", "filtered", "sof_folded",
              "lpm_nyet_groups_folded", "lpm_ack_candidates_kept", "setup_kept",
              "filtered_spans", "original_body_bytes", "kept_body_bytes")}
    result.update(run=capture.run, notices=dict(notices))
    return result


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("source", type=Path)
    ap.add_argument("--mode", choices=("raw", "sof", "idle"), default="idle")
    ap.add_argument("--vectors", type=Path, help="new testbench input file, may contain packet prefixes")
    args = ap.parse_args()
    policy = IdlePolicy(args.mode != "raw", args.mode == "idle")
    with ExitStack() as stack:
        raw = stack.enter_context(args.source.open("rb"))
        vectors = stack.enter_context(args.vectors.open("x", encoding="ascii")) if args.vectors else None
        result = estimate(blocks.read(raw), policy, vectors)
        if raw.read(1):
            raise ValueError("trailing data")
        print(json.dumps(result, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
