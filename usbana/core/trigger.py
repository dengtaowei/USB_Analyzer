"""Validate in-stream DATA rule markers and deferred event/summary records."""
from ..model import Packet, Notice, HS, FS, FilteredSpan
from ..contract import METADATA
from .usb import decode
from .bus import BusTracker
from ..watch import EVENTS


class TriggerTracker:
    def __init__(self, version, allowed=15, watch=True, response=None, on_bus=None):
        self.bus = BusTracker()
        self.on_bus = on_bus
        self.version, self.allowed = version, allowed
        self.event = self.pending = None
        self.watch = watch
        self.metadata = {}
        self.seen = set()
        self.packets = False
        self.reported_monitor = None
        self.response = response

    def _header(self, key):
        if key not in ("STAT", "RECFG", "BUS") and key in self.seen:
            raise ValueError("duplicate " + key + " summary")
        if ((key == "OMIT" and self.packets) or
                (key == "WINDOW" and (self.packets or "OMIT" in self.seen or "STAT" in self.seen)) or
                (key in ("STAT", "OMIT") and "WINDOW" in self.seen)):
            raise ValueError("conflicting FILTER summaries")
        self.seen.add(key)

    def feed(self, record, expected, previous):
        if isinstance(record, Packet) or isinstance(getattr(record, "detail", None), FilteredSpan):
            if "OMIT" in self.seen or (self.response and self.response.only):
                raise ValueError("packet in statistics-only capture")
            self.packets = True
        if self.pending:
            if (not isinstance(record, Packet) or record.speed not in (HS, FS) or
                    (record.seq, record.ticks) != self.pending):
                raise ValueError("missing FILTER trigger token")
            token = decode(record)
            if not token.good or token.pid not in ("SETUP", "IN", "OUT"):
                raise ValueError("invalid FILTER trigger token")
            self.pending = None
        if isinstance(record, Notice) and record.reason=="mark" and isinstance(record.detail,str):
            fields = record.detail.split(" ")
            if fields and fields[0] in METADATA:
                key = fields[0]
                extended = key=="STAT" and len(fields)==METADATA[key]+5
                if (not extended and len(fields)-1!=METADATA[key]) or (self.version!=2 and key!="BUS") or record.seq!=expected:
                    raise ValueError("invalid FILTER metadata")
                self._header(key)
                nums = [int(n) for n in fields[1:]]
                if any(not 0<=n<2**64 for n in nums) or any(not n or not all("0" <= c <= "9" for c in n) for n in fields[1:]):
                    raise ValueError("invalid metadata number")
                if key == "BUS":
                    row = self.bus.feed(record.ticks, nums)
                    if row:
                        if self.on_bus:
                            self.on_bus(row)
                        counts = self.metadata.setdefault("bus_events", {})
                        name = row["event"]
                        counts[name] = counts.get(name, 0) + 1
                        self.metadata["last_bus_event"] = row
                        if name == "hs_blind":
                            self.metadata["hs_blind_ticks"] = self.metadata.get("hs_blind_ticks", 0) + row["ticks"]
                    return True
                if self.response:
                    self.response.metadata(key, nums)
                if key in ("WATCH","NOTE"):
                    cause,ticks,seq = nums
                    code=cause & 31
                    if not 0<code<len(EVENTS) or cause & ~0x71f or seq>=expected or ticks>=1<<48:
                        raise ValueError("invalid watch marker")
                    info = dict(step=1+(cause>>8 & 3),event=EVENTS[code],ticks=ticks,
                                seq=seq,timeout=bool(cause&1024))
                    if key=="WATCH":
                        if not self.watch or self.event:
                            raise ValueError("unexpected watch trigger")
                        self.event = info
                    else:
                        self.metadata["note"]=info
                elif key=="RECFG":
                    if nums[0]>=1<<32 or nums[1]>=1<<48 or nums[2]>=1<<32:
                        raise ValueError("invalid update status")
                    self.metadata["updates"]=self.metadata.get("updates",0)+1
                    self.metadata["last_update"]=dict(generation=nums[0],applied_tick=nums[1],errno=nums[2])
                elif key=="WINDOW":
                    if nums[2]>1 or max(nums[1],nums[3])>=1<<48:
                        raise ValueError("invalid window metadata")
                    self.metadata["window"]=dict(skipped=nums[0],first_tick=nums[1],
                                                 clipped=bool(nums[2]),trigger_tick=nums[3])
                elif key=="COUNTS":
                    if max(nums[:5])>=1<<32 or nums[5]>=1<<48:
                        raise ValueError("invalid COUNTS fields")
                    self.metadata["watch_counts"]=dict(generation=nums[0],hits=nums[1:5],applied_tick=nums[5])
                elif key=="OMIT":
                    if nums[1]>=1<<48:
                        raise ValueError("invalid OMIT tick")
                    self.metadata["stats_only_packets"]=nums[0]
                else:
                    if nums[0]>4096 or (extended and (nums[0]==4096 or nums[21]>1023)):
                        raise ValueError("invalid statistics pipe")
                    if extended:
                        if self.reported_monitor and self.reported_monitor != (nums[0], nums[21]):
                            raise ValueError("conflicting statistics monitors")
                        self.reported_monitor = (nums[0], nums[21])
                        totals=self.metadata.setdefault("monitor",dict(address=nums[0]&127,
                            endpoint=nums[0]>>7&15,direction="in" if nums[0]&2048 else "out",
                            period_uf=nums[21],retries=0,toggle_errors=0,missed_periods=0,interval_samples=0))
                        totals["interval_samples"] += sum(nums[15:21])
                        for name,n in zip(("retries","toggle_errors","missed_periods"),nums[22:]):
                            totals[name]+=n
                    self.metadata["stat_records"]=self.metadata.get("stat_records",0)+1
                return True
        if (isinstance(record, Notice) and record.reason == "mark" and
                isinstance(record.detail, str) and record.detail.startswith("TRIG#")):
            text = record.detail
            if (self.version != 2 or self.event or len(text) != 6 or text[5] not in "1234"
                    or record.seq != expected or (previous is not None and record.ticks < previous)
                    or not self.allowed & (1 << (int(text[5])-1))):
                raise ValueError("unexpected FILTER trigger marker")
            self.pending = (record.seq, record.ticks)
            self.event = dict(rule=int(text[5]), seq=record.seq, ticks=record.ticks)

    def finish(self):
        self.bus.finish()
        if self.pending:
            raise ValueError("missing FILTER trigger token")
        if self.response:
            self.response.finish(self.seen)
        return self.event
