"""Immutable boundary objects. Unknown fields use None, never a guessed zero."""
from typing import NamedTuple, Optional, Union

UNKNOWN, FS, HS = 0, 1, 2
SPEEDS = {"unknown": UNKNOWN, "fs": FS, "hs": HS}


class Packet(NamedTuple):
    seq: int
    ticks: int
    raw: bytes
    speed: int = UNKNOWN
    rx_error: bool = False


class FilteredSpan(NamedTuple):
    last_seq: int
    last_tick: int
    wire_bytes: int
    sof: int
    lpm_nyet: int
    generation: int
    reasons: int

    @property
    def packets(self):
        return self.sof + 3 * self.lpm_nyet


class Notice(NamedTuple):
    seq: int     # first affected packet, or the next packet at a boundary
    ticks: int
    reason: str
    detail: Union[str, FilteredSpan] = ""

    def as_event(self):
        result = dict(self._asdict())
        if isinstance(self.detail, FilteredSpan):
            result["detail"] = dict(self.detail._asdict(), packets=self.detail.packets)
        return result


class Capture(NamedTuple):
    run: int
    hz: int
    records: object    # single-pass iterable of Packet and Notice
    version: int = 1   # UBA2 has explicit filtered intervals, even on a quiet bus


class Decoded(NamedTuple):
    packet: Packet
    pid: str
    check: str
    token: Optional[str] = None
    token_seq: Optional[int] = None
    addr: Optional[int] = None
    ep: Optional[int] = None
    payload: Optional[bytes] = None
    frame: Optional[int] = None

    @property
    def good(self):
        return not self.packet.rx_error and self.check in ("OK", "NONE")


def gap_length(notice):
    fields = notice.detail.split()
    if (len(fields) != 4 or fields[:2] != ["fifo", "lost"]
            or fields[3] != "packets" or not fields[2].isdigit()
            or not 0 < int(fields[2]) <= 0xffffffff):
        raise ValueError("invalid DMA loss notice")
    return int(fields[2])
