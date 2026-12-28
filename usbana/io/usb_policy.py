"""PS USB0 matching and endpoint policy shared by both host drivers."""
from typing import NamedTuple


class DeviceSpec(NamedTuple):
    vid: int
    pid: int
    serial: str
    timeout_ms: int

    def unique(self, matches):
        if len(matches) != 1:
            raise OSError("expected one Navigator PS USB0 (%s), found %d" % (self.serial, len(matches)))
        return matches[0]


def bulk_endpoints(endpoints):
    """Validate (address, is_bulk, max_packet) tuples in either enumeration order."""
    pipes = {}
    maxpacket = 0
    for address, bulk, size in endpoints:
        if not bulk or size not in (64, 512) or (address & 15) == 0:
            raise ValueError("expected FS/HS bulk endpoint")
        direction = address & 128
        if direction in pipes:
            raise ValueError("duplicate USB endpoint direction")
        pipes[direction] = address
        maxpacket = max(maxpacket, size)
    if len(pipes) != 2:
        raise ValueError("need one IN and one OUT")
    return pipes, maxpacket
