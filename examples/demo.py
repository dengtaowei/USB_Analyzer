"""Generate a synthetic USB bulk-only TEST UNIT READY exchange for offline replay."""
import argparse
from pathlib import Path

from usbana.io.blocks import blocks
from usbana.model import Capture, HS, Packet


def sample():
    # Device 7, tag 1. Each hex string includes the PID and any on-wire CRC.
    wire = [
        (0,     "e187d8"),  # EP1 OUT
        (16,    "c355534243010000000000000000000600000000000000000000000000000000abb0"),  # DATA0, 31-byte CBW
        (62,    "d2"),  # ACK
        (120,   "690741"),  # EP2 IN
        (136,   "5a"),  # NAK
        (350,   "690741"),  # retry
        (366,   "c3555342530100000000000000005422"),  # DATA0, 13-byte CSW
        (398,   "d2"),  # ACK
    ]
    return Capture(1, 60000000, [
        Packet(i, ticks, bytes.fromhex(raw), HS)
        for i, (ticks, raw) in enumerate(wire, 1)
    ])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", type=Path)
    path = parser.parse_args().target
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("xb") as stream:
        stream.writelines(blocks(sample()))
