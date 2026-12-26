"""Relate packet continuity to independent, potentially delayed BUS1 events."""
from collections import Counter, deque

from .bus import NAMES
from ..model import HS


def _reason(events):
    if "reset" in events:
        return "RESET_CANDIDATE"
    if "suspend" in events and "resume" in events:
        return "SUSPEND_RESUME"
    return events[0].upper() if events else "SOF_GAP"


def _join(gap, row):
    if max(row["start_tick"], gap["start_tick"]) < min(row["end_tick"], gap["end_tick"]):
        gap["overlap"].add(row["event"])


class BusTimeline:
    """One capture, single pass. Keep sparse evidence, never packet bodies."""
    def __init__(self, hz, limit=4096):
        if limit < 1 or hz <= 0:
            raise ValueError("invalid timeline limits")
        self.hz = hz
        self.breaks = deque(maxlen=limit)
        self.ahead = deque(maxlen=limit)
        self.counts = Counter()
        self.tick = self.seq = self.speed = 0
        self.frame = self.phase = None

    def observe(self, row):
        """Consume a closed interval from BusTracker. It can overlap several gaps."""
        for gap in reversed(self.breaks):
            if gap["end_tick"] <= row["start_tick"]:
                break
            _join(gap, row)
        if row["end_tick"] > self.tick:
            if len(self.ahead) == self.ahead.maxlen:
                self.counts["omitted_intervals"] += 1
            self.ahead.append(row)

    def boundary(self, reason):
        self.counts[reason] += 1
        self.frame = self.phase = None

    def packet(self, event):
        if not event.good and event.ep is None:
            self.boundary("packet_error")
            return
        if event.pid != "SOF":
            return
        p = event.packet
        hs = p.speed == HS
        if self.frame is not None:
            jump = (event.frame - self.frame) % 2048
            expected = jump == 1
            if hs:
                expected = jump <= 1 if self.phase is None else jump == int(self.phase == 7)
            dt = (p.ticks - self.tick) * (8000 if hs else 1000) / self.hz
            if not expected or p.speed != self.speed or not 0.75 <= dt <= 1.25:
                gap = dict(start_tick=self.tick, end_tick=p.ticks, before_seq=self.seq,
                           after_seq=p.seq, overlap=set())
                for row in self.ahead:
                    _join(gap, row)
                if len(self.breaks) == self.breaks.maxlen:
                    self.counts["omitted_breaks"] += 1
                self.breaks.append(gap)
                self.phase = None
            elif hs and jump == 1:
                self.phase = 0
            elif hs and self.phase is not None:
                self.phase += 1
        self.frame, self.tick, self.seq, self.speed = event.frame, p.ticks, p.seq, p.speed
        while self.ahead and self.ahead[0]["end_tick"] <= self.tick:
            self.ahead.popleft()

    def snapshot(self):
        rows = []
        for gap in self.breaks:
            events = [name for name in NAMES[1:] if name in gap["overlap"]]
            rows.append(dict(gap, overlap=events, reason=_reason(events)))
        c = self.counts
        return dict(sof_breaks=rows, correlated=sum(bool(g["overlap"]) for g in rows),
                    omitted_breaks=c["omitted_breaks"], omitted_intervals=c["omitted_intervals"],
                    capture_gaps=c["gap"], clock_losses=c["clock_loss"], truncations=c["truncated"],
                    packet_errors=c["packet_error"], resets=c["reset"])
