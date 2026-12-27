"""Shared stream pipeline. Inject optional observers and outputs at the boundary."""
from collections import Counter
import json
from .core.usb import TokenTracker
from .core.trigger import TriggerTracker
from .core.timeline import BusTimeline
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
    timeline = BusTimeline(capture.hz)
    summarized = 0
    trigger = TriggerTracker(capture.version, on_bus=timeline.observe)
    filtered = lost = sof = lpm = 0
    compact = sliced = omitted = 0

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
            timeline.boundary(event.reason)
        publish(event, ())

    for record in capture.records:
        trigger.feed(record, expected, previous_tick)
        if isinstance(record, Notice):
            if isinstance(record.detail, FilteredSpan):
                span = record.detail
                if record.seq != expected and not gap_known:
                    raise ValueError("filtered interval out of sequence")
                if record.seq < expected or (previous_tick is not None and record.ticks < previous_tick):
                    raise ValueError("non-monotonic filtered interval")
                expected, previous_tick = span.last_seq+1, span.last_tick
                filtered += span.packets
                summarized += span.nak_pairs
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
        timeline.packet(event)
        count += 1
        pids[event.pid] += 1
        compact += int(record.packed_nak)
        if record.original:
            sliced += 1
            omitted += record.omitted_payload
        if event.check not in ("OK", "NONE", "PL_OK"):
            errors[event.check] += 1
        if record.rx_error:
            errors["RX_ERROR"] += 1
        matches = tuple(rule.name for rule in rules if rule.matches(event))
        hits.update(matches)
        publish(event, matches)
    result = dict(run=capture.run, tick_hz=capture.hz, packets=count, pids=dict(pids),
                errors=dict(errors), notices=dict(notices), plugin_errors=failures,
                rule_hits={name: hits[name] for name in hit_keys})
    if capture.speed:
        result["speed"] = "fs" if capture.speed == 1 else "hs"
    result.update(trigger.metadata)
    result['timeline'] = timeline.snapshot()
    if trigger.finish():
        result["trigger"] = trigger.event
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
                      sof_folded=sof, lpm_nyet_groups_folded=lpm, summarized_nak_pairs=summarized,
                      accounted_packets=count+filtered+lost+trigger.metadata.get("stats_only_packets",0))
    if compact or sliced:
        result.update(packed_nak_pairs=compact, sliced_packets=sliced, omitted_payload_bytes=omitted)
    return result
