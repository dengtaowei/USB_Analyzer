"""Shared stream pipeline. Inject optional observers and outputs at the boundary."""
from collections import Counter
import json
from .core.usb import TokenTracker
from .model import Notice, FilteredSpan, gap_length


def analyze(capture, rules=(), plugins=(), emit=lambda event, hits, annotations: None):
    tracker = TokenTracker(capture.hz)
    hits, pids, errors, notices = Counter(), Counter(), Counter(), Counter()
    hit_keys = [r.name for r in rules]
    active = dict(plugins)
    failures = {}
    count = 0
    expected = 1
    gap_known = False
    previous_tick = None
    filtered = lost = sof = lpm = 0

    def annotation(value):
        if isinstance(value, str):
            return value
        if not isinstance(value, dict):
            raise TypeError("expected a string, JSON object or None")
        # Detach any mutable decoder state and reject non-JSON values here,
        # while an error still affects only the offending decoder.
        return json.loads(json.dumps(value, allow_nan=False))

    def publish(event, matches):
        notes = {}
        for name, plugin in list(active.items()):
            try:
                result = plugin(event)
                if result is not None:
                    notes[name] = annotation(result)
            except Exception as exc:
                failures[name] = type(exc).__name__ + ": " + str(exc)
                del active[name]
        emit(event, matches, notes)

    def boundary(event):
        notices[event.reason] += 1
        if event.reason != "mark":
            tracker.reset()
        publish(event, ())

    for record in capture.records:
        if isinstance(record, Notice):
            if isinstance(record.detail, FilteredSpan):
                span = record.detail
                if record.seq != expected and not gap_known:
                    raise ValueError("filtered interval out of sequence")
                if record.seq < expected or (previous_tick is not None and record.ticks < previous_tick):
                    raise ValueError("non-monotonic filtered interval")
                expected, previous_tick = span.last_seq+1, span.last_tick
                filtered += span.packets
                sof += span.sof
                lpm += span.lpm_nyet
                gap_known = False
            elif record.reason == "gap" and record.detail.startswith("fifo lost "):
                n = gap_length(record)
                if record.seq < expected or (record.seq != expected and not gap_known):
                    raise ValueError("gap out of sequence")
                expected = record.seq+n
                lost += n
                gap_known = False
            elif record.reason in ("gap", "filtered", "truncated"):
                gap_known = True
            boundary(record)
            continue
        if record.seq < expected:
            raise ValueError("non-monotonic packet sequence")
        if previous_tick is not None and record.ticks < previous_tick:
            raise ValueError("non-monotonic tick count")
        if record.seq > expected and not gap_known:
            boundary(Notice(expected, record.ticks, "gap", "missing packets %d..%d" %
                            (expected, record.seq-1)))
        expected, previous_tick, gap_known = record.seq + 1, record.ticks, False
        event = tracker.feed(record)
        count += 1
        pids[event.pid] += 1
        if event.check not in ("OK", "NONE"):
            errors[event.check] += 1
        if record.rx_error:
            errors["RX_ERROR"] += 1
        matches = tuple(rule.name for rule in rules if rule.matches(event))
        hits.update(matches)
        publish(event, matches)
    result = dict(run=capture.run, tick_hz=capture.hz, packets=count, pids=dict(pids),
                errors=dict(errors), notices=dict(notices), plugin_errors=failures,
                rule_hits={name: hits[name] for name in hit_keys})
    summaries = {}
    for name, plugin in active.items():
        try:
            finish = getattr(plugin, "summary", None)
            if finish is not None:
                summaries[name] = annotation(finish())
        except Exception as exc:
            failures[name] = type(exc).__name__ + ": " + str(exc)
    if summaries:
        result["plugin_summaries"] = summaries
    if capture.version == 2 or filtered or lost:
        result.update(filtered_packets=filtered, dropped_packets=lost,
                      sof_folded=sof, lpm_nyet_groups_folded=lpm,
                      accounted_packets=count+filtered+lost)
    return result
