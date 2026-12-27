"""Sparse one-second FILTER coverage by PL clock. No fake packets for quiet periods."""
import json

from .model import Notice, FilteredSpan, gap_length


class Windows:
    def __init__(self, output, hz):
        self.out = output
        self.hz = hz
        self.row = None

    def flush(self):
        if self.row is not None:
            print(json.dumps(self.row, sort_keys=True), file=self.out, flush=True)
            self.row = None

    def feed(self, event):
        item = event if isinstance(event, Notice) else event.packet
        second = item.ticks // self.hz
        if self.row is None or second != self.row["second"]:
            self.flush()
            self.row = dict(second=second, first_seq=item.seq, kept=0,
                            kept_bytes=0, errors=0, filtered=0, filtered_bytes=0,
                            dropped=0, sof=0, lpm_nyet_groups_folded=0)
        r = self.row
        r["last_seq"] = item.seq
        if isinstance(item, Notice):
            if isinstance(item.detail, FilteredSpan):
                span = item.detail
                if span.last_tick // self.hz != second:
                    raise ValueError("summary crosses PL second")
                r["last_seq"] = span.last_seq
                r["filtered"] += span.packets
                r["filtered_bytes"] += span.wire_bytes
                if span.polls:
                    r["summarized_nak_pairs"] = r.get("summarized_nak_pairs", 0)+span.nak_pairs
                r["sof"] += span.sof
                r["lpm_nyet_groups_folded"] += span.lpm_nyet
            elif item.reason == "gap" and item.detail.startswith("fifo lost "):
                n = gap_length(item)
                r["dropped"] += n
                r["last_seq"] += n-1
            else:
                # A missing block has no reliable packet count or duration.
                # Preserve the boundary in the event log, never infer a loss size.
                r["incomplete"] = True
        else:
            r["kept"] += 1
            r["kept_bytes"] += len(item.raw)+len(item.suffix)
            if item.original:
                r["sliced"] = r.get("sliced", 0)+1
                r["omitted_payload_bytes"] = r.get("omitted_payload_bytes", 0) + item.omitted_payload
            r["errors"] += int(not event.good)
            r["sof"] += int(event.pid == "SOF" and event.good)
