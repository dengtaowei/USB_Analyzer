"""Compare captures without assuming a device, endpoint, or payload pattern."""
import argparse
from collections import Counter
import json

from usbana.contract import FS_SOF, HS_SOF
from usbana.core.usb import TokenTracker
from usbana.io.blocks import read
from usbana.model import FS, HS, Notice


def audit(trace):
    tracker = TokenTracker(trace.hz)
    counts = Counter()
    pids = Counter()
    prev = None
    for row in trace.records:
        if isinstance(row, Notice):
            counts[row.reason] += 1
            if row.reason != "mark":
                prev = None
                tracker.reset()
            continue
        item = tracker.feed(row)
        counts["packets"] += 1
        pids[item.pid] += 1
        if not item.good:
            counts["invalid"] += 1
            if row.rx_error:
                counts["rx_error"] += 1
            continue
        if item.pid == "NAK":
            if not item.token or item.inferred:
                counts["nak_without_confirmed_token"] += 1
            if row.packed_nak:
                counts["packed_nak"] += 1
        if item.pid == "SOF" and row.speed in (FS, HS):
            if prev and prev.packet.speed == row.speed:
                dt = row.ticks - prev.packet.ticks
                df = (item.frame - prev.frame) % 2048
                nom, tol = (FS_SOF, 64) if row.speed == FS else (HS_SOF, 32)
                if abs(dt*60000000-nom*trace.hz) > tol*trace.hz:
                    counts["sof_period_anomalies"] += 1
                if df != 1 and (row.speed == FS or df != 0):
                    counts["sof_number_anomalies"] += 1
            prev = item
    return dict(run=trace.run, speed=trace.speed, pids=dict(pids), counts=dict(counts))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+")
    for name in parser.parse_args().paths:
        with open(name,"rb") as stream:
            print(json.dumps(audit(read(stream)),sort_keys=True))
