"""FILTER capture policy. Keep this separate from post-capture display rules."""
import struct
import json
from pathlib import Path
from typing import NamedTuple
from . import watch, contract as wire

BASE_BYTES = wire.FILTER_WORDS * 4
BANK_BYTES = wire.BANK_WORDS * 4
EDIT_OFFSET = BASE_BYTES + wire.OPTIONS_WORDS * 4


class Effects(NamedTuple):
    sof: bool = False
    lpm: bool = False
    sliced: bool = False
    triggers: int = 0
    watch: bool = False
    nak_summary_ms: int = 0
    poll_address: int = 0
    in_nak: bool = False
    ping_nak: bool = False

    @property
    def packed_nak(self):
        return self.in_nak or self.ping_nak

    def validate_poll(self, address, ping):
        if (self.poll_address not in (0, address) or
                not (self.ping_nak if ping else self.in_nak)):
            raise ValueError("unexpected NAK address or token for this capture policy")

    def validate_span(self, tick, span):
        if (span.sof and not self.sof) or (span.lpm_nyet and not self.lpm):
            raise ValueError("unexpected filtered interval for this capture policy")
        if span.polls:
            period = self.nak_summary_ms * 60000
            if not period or tick // period != span.last_tick // period:
                raise ValueError("unexpected NAK summary or window")
            for row in span.polls:
                self.validate_poll(row.address, row.ping)


class ResponsePolicy:
    """Request-dependent checks. The archive reader never unpacks a register bank."""
    def __init__(self, bank):
        self.extended = len(bank) == BANK_BYTES
        self.window = self.only = self.stats = False
        self.monitor = None
        if self.extended:
            pre, period, opts = struct.unpack_from("<3I", bank, BASE_BYTES)
            self.window = pre != 0xffffffff
            self.stats, self.only = bool(period), bool(opts & 256)
            if opts >> 31:
                self.monitor = (opts >> 9 & 4095, opts >> 21 & 1023)

    def metadata(self, key, values):
        if (not self.extended or (key == "WINDOW" and not self.window) or
                (key == "OMIT" and not self.only) or (key == "STAT" and not self.stats)):
            raise ValueError("unexpected " + key + " for capture policy")
        if key == "STAT":
            extended = len(values) > wire.FIELDS_STAT
            if ((extended and (values[0], values[wire.FIELDS_STAT]) != self.monitor) or
                    (not extended and self.monitor and self.monitor[0] == values[0])):
                raise ValueError("statistics monitor does not match request")

    def finish(self, seen):
        for key, required in (("COUNTS", self.extended), ("WINDOW", self.window), ("OMIT", self.only)):
            if required != (key in seen):
                raise ValueError("missing or unexpected " + key + " summary")


# This catalog is embedded into the Qt application as a resource.
PRESETS = {p["id"]: p["policy"] for p in
           json.loads(Path(__file__).with_name("presets.json").read_text(encoding="utf-8"))}


_PIDS = ("DATA0", "DATA1", "DATA2", "MDATA")


def _uint(x, hi):
    if type(x) is float and x.is_integer():
        x = int(x)
    if type(x) is not int or not 0 <= x <= hi:
        raise ValueError("expected an integer in 0..%d" % hi)
    return x


def _slot(rule):
    if type(rule) is not dict:
        raise ValueError("expected a rule object")
    r = rule.copy()
    action = r.pop("action", None)
    direction = r.pop("direction", "both")
    if action not in ("keep", "slice", "trigger") or direction not in ("in", "out", "both", "setup"):
        raise ValueError("invalid action or direction")
    setup = direction == "setup"
    ep = r.pop("endpoints", [0] if setup else None)
    ids = r.pop("pids", ["DATA0"] if setup else list(_PIDS))
    if type(ep) is not list or not ep:
        raise ValueError("expected a nonempty endpoints list")
    if type(ids) is not list or not ids:
        raise ValueError("expected a nonempty pids list or omit pids for defaults")
    key = ("", "keep", "slice", "trigger").index(action) << 29
    key |= (1 << 31) if setup else ("", "in", "out", "both").index(direction) << 23
    key |= _uint(r.pop("address", 0), 127) << 16
    for n in ep:
        key |= 1 << _uint(n, 15)
    for pid in ids:
        if pid not in _PIDS:
            raise ValueError("invalid DATA PID")
        key |= 1 << (25 + _PIDS.index(pid))
    lo = _uint(r.pop("min_payload", 8 if setup else 64 if action == "slice" else 0), 1024)
    hi = _uint(r.pop("max_payload", 8 if setup else 1024), 1024)
    offset = _uint(r.pop("offset", 0), 1023)
    mask = _uint(r.pop("mask", 0), 0xffffffff)
    value = _uint(r.pop("value", 0), 0xffffffff)
    if r:
        raise ValueError("unknown rule field " + str(sorted(r)))
    return struct.pack("<4I", key, lo | hi << 11 | offset << 22, value, mask)


def encode(spec):
    if type(spec) is not dict:
        raise ValueError("expected hardware filter object")
    obj = spec.copy()
    rules = obj.pop("rules", [])
    if type(rules) is not list or len(rules) > 4:
        raise ValueError("expected 0..4 FILTER rules")
    control = _uint(obj.pop("poll_address", 0), 127) << 4
    for i, name in enumerate(("sof", "lpm", "in_nak", "ping_nak")):
        flag = obj.pop(name, False)
        if type(flag) is not bool:
            raise ValueError(name + " must be boolean")
        control |= int(flag) << i
    period = _uint(obj.pop("nak_summary_ms", 0), 1000)
    if period not in (0, 10, 100, 1000):
        raise ValueError("nak_summary_ms must be 0, 10, 100 or 1000")
    control |= (0, 10, 100, 1000).index(period) << wire.POLL_SHIFT
    post = _uint(obj.pop("post_ms"), 43200000) if "post_ms" in obj else 0xffffffff
    ext = watch.extension(obj)
    if obj:
        raise ValueError("unknown FILTER field " + str(sorted(obj)))
    bank = struct.pack("<2I", control, post)
    bank += b"".join(_slot(r) for r in rules) + bytes(16*(4-len(rules)))
    bank += ext
    effects(bank)
    return bank


def effects(bank):
    if not isinstance(bank, bytes) or len(bank) not in (BASE_BYTES, BANK_BYTES):
        raise ValueError("invalid FILTER configuration size")
    control, post = struct.unpack_from("<2I", bank)
    if control >> (wire.POLL_SHIFT+2):
        raise ValueError("invalid FILTER header")
    triggers = used = 0
    sliced = False
    for i in range(4):
        key, length, value, mask = struct.unpack_from("<4I", bank, 8 + 16*i)
        if not (key or length or value or mask):
            continue
        ep, direction, pid = key & 65535, key >> 23 & 3, key >> 25 & 15
        action, setup = key >> 29 & 3, key >> 31
        lo, hi, offset = length & 2047, length >> 11 & 2047, length >> 22
        if i != used or not ep or not pid or not action or not lo <= hi <= 1024:
            raise ValueError("invalid FILTER rule or length range")
        if setup and (direction, ep, pid, lo, hi) != (0, 1, 1, 8, 8) or not setup and not direction:
            raise ValueError("SETUP requires EP0 DATA0 and 8 bytes")
        if action == 2 and (ep & 1 or lo < 64):
            raise ValueError("slicing requires nonzero endpoints and at least 64 bytes")
        if value & ~mask or (not mask and offset) or offset + (mask.bit_length()+7)//8 > hi:
            raise ValueError("invalid mask, offset or value")
        sliced |= action == 2
        triggers |= int(action == 3) << i
        used += 1
    stages, armed, period = watch.validate(bank[BASE_BYTES:], triggers) if bank[BASE_BYTES:] else (0, False, 0)
    if not (used or stages or period or control & 15) or (post != 0xffffffff and
            (not (triggers or armed) or post > 43200000)):
        raise ValueError("enable a filter option or rule, post_ms requires a trigger")
    summary = (0, 10, 100, 1000)[control >> wire.POLL_SHIFT]
    if summary and (not control & 12 or period):
        raise ValueError("NAK summary requires IN/PING compression and stats_ms disabled")
    return Effects(sof=bool(control & 1), lpm=bool(control & 2), sliced=sliced,
                   triggers=triggers, watch=armed, nak_summary_ms=summary,
                   poll_address=(control >> 4) & 127, in_nak=bool(control & 4),
                   ping_nak=bool(control & 8))
