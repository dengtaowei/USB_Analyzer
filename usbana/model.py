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
    # raw is a contiguous prefix only when sliced. Never glue a suffix to it.
    original: int = 0
    suffix: bytes = b""
    packed_nak: bool = False

    @property
    def wire_size(self):
        return self.original or len(self.raw)

    @property
    def omitted_payload(self):
        """Missing payload only. Neither the PID nor the USB CRC is payload."""
        return self.original - len(self.raw) - len(self.suffix) - 2 if self.original else 0


class PollSummary(NamedTuple):
    key: int  # addr[6:0] | ep[10:7] | ping[11]
    pairs: int
    first: int
    last: int
    shortest: int
    longest: int

    @property
    def address(self):
        return self.key & 127

    @property
    def ping(self):
        return bool(self.key & 2048)


class FilteredSpan(NamedTuple):
    last_seq: int
    last_tick: int
    wire_bytes: int
    sof: int
    lpm_nyet: int
    generation: int
    reasons: int
    polls: tuple = ()

    @property
    def nak_pairs(self):
        return sum(p.pairs for p in self.polls)

    @property
    def packets(self):
        return self.sof + 3 * self.lpm_nyet + 2 * self.nak_pairs


class Notice(NamedTuple):
    seq: int     # first affected packet, or the next packet at a boundary
    ticks: int
    reason: str
    detail: Union[str, FilteredSpan] = ""

    def as_event(self):
        result = dict(self._asdict())
        if isinstance(self.detail, FilteredSpan):
            result["detail"] = dict(self.detail._asdict(), packets=self.detail.packets)
            result["detail"]["polls"] = [dict(p._asdict(), address=p.address,
                endpoint=p.key >> 7 & 15, token="PING" if p.ping else "IN") for p in self.detail.polls]
        return result


class Capture(NamedTuple):
    run: int
    hz: int
    records: object    # single-pass iterable of Packet and Notice
    version: int = 1   # UBA2 has explicit filtered intervals, even on a quiet bus
    speed: int = UNKNOWN  # monitored link, independent of the upload transport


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
    inferred: bool = False  # token association without confirmed hardware timing

    @property
    def good(self):
        return not self.packet.rx_error and self.check in ("OK", "NONE", "PL_OK")

    @property
    def payload_length(self):
        if self.packet.original:
            return self.packet.original - 3
        return None if self.payload is None else len(self.payload)

    def retained_payload(self, offset, size):
        """A known contiguous range at a payload offset, or None for a hole."""
        length = self.payload_length
        if length is None or min(offset, size) < 0 or offset + size > length:
            return None
        if not self.packet.original:
            return self.payload[offset:offset + size]
        if offset + size <= len(self.packet.raw) - 1:
            return self.packet.raw[1 + offset:1 + offset + size]
        start = length - len(self.packet.suffix)
        if offset >= start:
            return self.packet.suffix[offset - start:offset - start + size]
        return None


def gap_length(notice):
    fields = notice.detail.split()
    if (len(fields) != 4 or fields[:2] != ["fifo", "lost"]
            or fields[3] != "packets" or not fields[2].isdigit()
            or not 0 < int(fields[2]) <= 0xffffffff):
        raise ValueError("invalid DMA loss notice")
    return int(fields[2])
