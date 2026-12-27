"""Capture control above an ordered transport. No archive or file ownership."""
from typing import NamedTuple
from .transport import read_exact, send_request, REQUEST, REPLY
from ..contract import CAP_FILTER, CAP_WATCH, CAP_FS, CAP_POLL_SUMMARY, START_FS_BIT
from ..hardware import BASE_BYTES, Effects, ResponsePolicy, effects, encode, PRESETS


class CapturePlan(NamedTuple):
    profile: str
    request: bytes
    capability: int
    effects: Effects

    @property
    def version(self):
        return (b"UBA2", 2) if self.profile != "raw" else (b"UBA1", 1)

    @property
    def response(self):
        return ResponsePolicy(self.request[REQUEST.size:])

    def negotiate(self, link):
        if not self.capability:
            return
        send_request(link, REQUEST.pack(b"CAP2", 0, 0))
        tag, err, caps = REPLY.unpack(read_exact(link, REPLY.size))
        if tag != b"CAP2" or err or (caps & self.capability) != self.capability:
            need = "FS" if self.capability & CAP_FS and not caps & CAP_FS else "FILTER"
            if self.capability & CAP_POLL_SUMMARY and not caps & CAP_POLL_SUMMARY:
                need = "NAK summary"
            raise ValueError("board does not support %s, update PL and PS firmware" % need)

    def block_length(self, link):
        tag, err, n = REPLY.unpack(read_exact(link, REPLY.size))
        if self.profile == "filter" and tag == b"BLK2" and err == 95:
            raise ValueError("board rejected %s, verify %s bitstream and PS firmware" %
                             (self.request[:4].decode(), self.profile.upper()))
        if tag != (b"BLK1" if self.profile == "raw" else b"BLK2") or err:
            raise ValueError("DMA response %r, board errno %d" % (tag, err))
        return n


def plan(run, ms, test=False, profile=None, bank=None, speed="hs"):
    if speed not in ("fs","hs") or (speed=="fs" and test):
        raise ValueError("select FS or HS, selftest requires HS")
    if profile is None:
        profile = "filter" if bank is not None else "raw"
    if profile not in ("raw", "filter") or (test and profile != "raw"):
        raise ValueError("choose raw or filter, selftest requires raw")
    if profile == "filter":
        if bank is None:
            bank = encode(PRESETS["poll"])
        cmd, cap, allowed = b"FILT", CAP_FILTER | (CAP_WATCH if len(bank)>BASE_BYTES else 0), effects(bank)
    else:
        if bank is not None:
            raise ValueError("hardware policy requires filter mode")
        cmd, cap, allowed = b"TST1" if test else b"REC1", 0, Effects()
    if allowed.nak_summary_ms:
        cap |= CAP_POLL_SUMMARY
    if speed=="fs":
        cap|=CAP_FS
        if bank and len(bank)>BASE_BYTES:
            opts=int.from_bytes(bank[80:84],"little")
            if (opts>>31) and (opts>>21)&7:
                raise ValueError("FS monitor period_uf must be a multiple of 8")
    limit = 3600000 if profile == "raw" else 43200000
    if not 0 < run < 2**64 or not 100 <= ms <= limit:
        raise ValueError("need a positive run ID and 100..%d ms" % limit)
    return CapturePlan(profile, REQUEST.pack(cmd, ms | ((speed=="fs")<<START_FS_BIT), run) + (bank or b""), cap, allowed)
