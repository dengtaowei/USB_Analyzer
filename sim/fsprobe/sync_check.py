"""Offline FS token diagnostics. Never infer packets into a capture."""
import argparse
from collections import Counter
from pathlib import Path

from usbana.core.usb import decode
from usbana.io.blocks import read
from usbana.model import FS, Packet
from .report import inspect, load


def lsb(data):
    return "".join(format(b, "08b")[::-1] for b in data)


def sof_symbols(frame):
    """Rebuild an expected FS SOF solely from its 11-bit frame number."""
    crc = 31
    for bit in range(11):
        crc = (crc >> 1) ^ (20 if (crc ^ (frame >> bit)) & 1 else 0)
    raw = b"\x80\xa5" + (frame | ((crc ^ 31) << 11)).to_bytes(2, "little")
    bits = lsb(raw).replace("111111", "1111110")
    j = True
    levels = []
    for bit in bits:
        if bit == "0":
            j = not j
        levels.append("J" if j else "K")
    return bits, "".join(levels)


def token(levels):
    """Decode only a complete, CRC-checked token. Assume idle J before SYNC."""
    prev = "J"
    ones = 0
    bits = []
    for level in levels:
        if level not in "JK":
            raise ValueError("invalid line state")
        same = level == prev
        prev = level
        if ones == 6:
            if same:
                raise ValueError("missing stuffed zero")
            ones = 0
            continue
        ones = ones + 1 if same else 0
        bits.append(int(same))
    if ones == 6 or len(bits) != 32:
        raise ValueError("incomplete token or extra bits")
    raw = bytes(sum(bit << k for k, bit in enumerate(bits[i:i+8])) for i in range(0, 32, 8))
    item = decode(Packet(0, 0, raw[1:], FS))
    if raw[0] != 0x80 or item.pid not in ("IN", "OUT", "SETUP", "SOF", "PING") or not item.good:
        raise ValueError("SYNC, PID or CRC5 mismatch")
    return raw


def probe(words, lo, hi, shift=0):
    """Select the first K..SE0 within the given trigger-relative tick range."""
    cmd = inspect(words, shift)[3]
    events = [(t, b & 3) for t, b in cmd if lo <= t <= hi]
    start = next((t for t, v in events if v == 2), None)
    if start is None:
        raise ValueError("no K")
    end = next((t for t, v in events if t > start and v == 0), None)
    if end is None:
        raise ValueError("no SE0")
    # RXCMDs report changes. During turnaround and data cycles retain the
    # last reported state. At 60 MHz a nominal FS bit spans five clocks.
    levels = []
    i = 0
    for t in range(start + 2, end, 5):
        while i + 1 < len(events) and events[i+1][0] <= t:
            i += 1
        levels.append("SJKX"[events[i][1]])
    symbols = "".join(levels)
    return start, end, token(symbols), symbols


def compare_sof(trace):
    """Compare isolated FS frame gaps with nearby records without using PID guesses."""
    if trace.speed != FS or trace.hz != 60000000:
        raise ValueError("requires a 60 MHz FS archive")
    counts = Counter()
    prev = None
    slot = []
    for row in trace.records:
        if not isinstance(row, Packet):
            prev = None
            slot = []
            continue
        frame = decode(row).frame if row.raw[:1] == b"\xa5" else None
        if frame is None:
            # +/-2 us about the expected SOF. Exclude subsequent polls.
            if prev and abs(row.ticks - prev[0] - 60000) <= 120:
                slot.append(row)
            continue
        if prev and (frame - prev[1]) % 2048 != 1:
            if (frame - prev[1]) % 2048 != 2 or abs(row.ticks - prev[0] - 120000) > 64:
                counts["other_gaps"] += 1
            elif len(slot) > 1:
                counts["ambiguous"] += 1
            else:
                bits, states = sof_symbols((prev[1] + 1) % 2048)
                pos = states.find("KJKJKK", 8)
                counts["gaps"] += 1
                counts[("fragment" if slot else "silent") +
                       ("_pattern" if pos >= 0 else "_no_pattern")] += 1
                if slot and pos >= 0:
                    expected = bits[pos + 6:]
                    actual = lsb(slot[0].raw)
                    n = min(len(expected), len(actual))
                    counts["bits"] += n
                    counts["mismatch"] += sum(a != b for a, b in zip(expected, actual))
                    if n and expected[:n] == actual[:n]:
                        counts["matched"] += 1
        prev = row.ticks, frame
        slot = []
    return counts


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--window", nargs=2, type=int, metavar=("START", "END"))
    args = parser.parse_args()
    total = Counter()
    for path in args.paths:
        if args.window:
            words = load(path)[1]
            result = probe(words, *args.window)
            if probe(words, *args.window, shift=10) != result:
                raise ValueError("phase mismatch")
            start, end, data, symbols = result
            print(path.name, start, end, data.hex(), symbols)
        else:
            with path.open("rb") as stream:
                stats = compare_sof(read(stream))
            total.update(stats)
            print(path.name, dict(stats))
    if not args.window:
        print("total", dict(total))
