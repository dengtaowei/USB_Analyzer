"""Hardware integrity and short-transfer test. Use a known, immutable fixture."""
import argparse
import hashlib
import json
from pathlib import Path
import statistics
import time

from .extensions import backend
from .io import upload


def check(link, reference, pause=0.0):
    start = time.perf_counter()
    link.write(b"GET1")
    magic, status, size = upload.REPLY.unpack(upload._exact(link, upload.REPLY.size))
    if (magic, status, size) != (b"UPL1", 0, len(reference)):
        raise ValueError("unexpected response")
    if pause:
        time.sleep(pause)
    data = upload._exact(link, size)
    elapsed = time.perf_counter() - start
    if data != reference:
        raise ValueError("received capture differs from reference")
    return elapsed


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("reference", type=Path)
    parser.add_argument("--runs", type=int, default=100)
    args = parser.parse_args()
    if args.runs < 1:
        parser.error("positive run count required")
    raw = args.reference.read_bytes()
    connect = backend("usb0")
    with connect() as link:
        times = [check(link, raw) for _ in range(args.runs)]
        stall = check(link, raw, pause=0.25)
        result = dict(bytes_per_run=len(raw), sha256=hashlib.sha256(raw).hexdigest(),
                      repeats=len(times), max_packet=link.maxpacket,
                      bulk_in=hex(link.pipes[128]), bulk_out=hex(link.pipes[0]),
                      median_ms=round(statistics.median(times)*1000, 3),
                      worst_ms=round(max(times)*1000, 3),
                      replay_MBps=round(len(raw)*len(times)/sum(times)/1e6, 2),
                      paused_ms=250, paused_total_ms=round(stall*1000, 3))
    with connect() as reopened:
        check(reopened, raw)
    result.update(reopened=True, identical_runs=len(times)+2)
    print(json.dumps(result, sort_keys=True, indent=2))


if __name__ == "__main__":
    main()
