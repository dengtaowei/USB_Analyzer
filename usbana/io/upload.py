"""Pull one immutable UBA1 capture from an ordered, request-driven transport."""
import hashlib
import os
from time import perf_counter

from . import blocks
from ..model import Packet

from .transport import REPLY, read_exact as _exact, send_request


def receive(link, target, limit=1 << 30, expected_run=None):
    """Keep incomplete bytes out of the final pathname, including on CRC failure."""
    part = target.with_name(target.name + ".partial")
    if target.exists():
        raise FileExistsError(str(target))
    stream = part.open("xb+")
    try:
        with stream:
            send_request(link, b"GET1")
            magic, status, total = REPLY.unpack(_exact(link, REPLY.size))
            if magic != b"UPL1" or status:
                raise ValueError("bad UPL1 response (device error %d)" % status)
            if not blocks.HEADER.size <= total <= limit or total % 8:
                raise ValueError("invalid or oversized upload")
            digest = hashlib.sha256()
            start = perf_counter()
            left = total
            while left:
                data = _exact(link, min(left, blocks.BLOCK_SIZE))
                stream.write(data)
                digest.update(data)
                left -= len(data)
            elapsed = perf_counter() - start
            stream.seek(0)
            capture = blocks.read(stream)
            if expected_run is not None and capture.run != expected_run:
                raise ValueError("expected run %d, received run %d" % (expected_run, capture.run))
            packets = gaps = 0
            for rec in capture.records:
                if isinstance(rec, Packet):
                    packets += 1
                elif rec.reason == "gap":
                    gaps += 1
            if stream.read(1):
                raise ValueError("trailing bytes after LAST")
            result = dict(run=capture.run, bytes=total, packets=packets, gaps=gaps,
                          sha256=digest.hexdigest(), transfer_s=round(elapsed, 6))

        if os.name == "nt":
            # Windows rename fails if the destination already exists.
            os.rename(str(part), str(target))
            part = None
        else:
            os.link(str(part), str(target))
        return result
    finally:
        if part is not None:
            part.unlink()
