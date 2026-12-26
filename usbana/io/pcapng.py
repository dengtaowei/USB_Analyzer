"""PCAPNG USB 2.0 link-layer export, no pseudo-packets for missing intervals."""
import struct

def _block(out, typ, payload):
    n = 12 + len(payload)
    out.write(struct.pack("<II", typ, n) + payload + struct.pack("<I", n))


class Writer:
    def __init__(self, out, hz, link=288):
        self.hz, self.out = hz, out
        _block(out, 0x0a0d0d0a, struct.pack("<IHHq", 0x1a2b3c4d, 1, 0, -1))
        # if_tsresol=9 (decimal nanoseconds), zero epoch is capture-relative.
        _block(out, 1, struct.pack("<HHIHHB3xHH", link, 0, 65535, 9, 1, 9, 0, 0))

    def write(self, packet):
        ns = (packet.ticks * 1000000000 + self.hz//2) // self.hz
        n = len(packet.raw)
        head = struct.pack("<IIIII", 0, ns >> 32, ns & 0xffffffff, n, packet.wire_size)
        _block(self.out, 6, head + packet.raw + bytes(-n % 4))
