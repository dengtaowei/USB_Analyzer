"""BUS1 sideband. Event edges use PL time, never the packet arrival order."""
from ..model import Notice

OPEN, CUT, LEFT, ESTIMATE, CANDIDATE = 1, 2, 4, 8, 16
NAMES = ("", "reset", "suspend", "resume", "hs_blind")


class BusTracker:
    def __init__(self):
        self.pending = None

    def feed(self, tick, fields):
        kind, first, last, flags = fields
        if (not 1 <= kind <= 4 or not 0 <= first <= last == tick < 1 << 48 or
                not 0 <= flags < 32 or flags & 3 == 3 or
                (kind == 4 and flags & ~CUT)):
            raise ValueError("invalid BUS interval")
        if kind != 4:
            if flags & OPEN:
                if self.pending:
                    raise ValueError("overlapping BUS signals")
                self.pending = kind, first, last, flags & ~OPEN
                return
            if (not self.pending or (kind, first) != self.pending[:2] or
                    last < self.pending[2] or flags & self.pending[3] != self.pending[3]):
                raise ValueError("unmatched BUS edge")
            self.pending = None
        return dict(event=NAMES[kind], start_tick=first, end_tick=last,
                    ticks=last-first, clipped=bool(flags & CUT), left_open=bool(flags & LEFT),
                    estimated=bool(flags & ESTIMATE), candidate=bool(flags & CANDIDATE))

    def finish(self):
        if self.pending:
            raise ValueError("unterminated BUS interval")


def intervals(capture):
    """Iterate a complete archive in completion order with bounded memory."""
    tracker = BusTracker()
    for record in capture.records:
        if not isinstance(record, Notice):
            continue
        if record.reason == "gap" and str(record.detail).startswith("missing blocks"):
            raise ValueError("missing blocks in BUS timeline")
        if record.reason != "mark" or not str(record.detail).startswith("BUS "):
            continue
        parts = record.detail.split(" ")[1:]
        if len(parts) != 4 or any(not s or not all("0" <= c <= "9" for c in s) for s in parts):
            raise ValueError("invalid BUS fields")
        row = tracker.feed(record.ticks, list(map(int, parts)))
        if row:
            row["duration_ms"] = row["ticks"] * 1000 / capture.hz
            yield row
    tracker.finish()
