"""Event program compiler. Units are ULPI ticks, except for fields ending in ms."""
import json
import struct
from . import contract as wire
from pathlib import Path

EVENTS = json.loads(Path(__file__).with_name("events.json").read_text(encoding="utf8"))
DIRECTIONS = ["any", "in", "out", "setup", "ping"]
EXTENSION = struct.Struct("<%dI" % wire.EXT_WORDS)


def number(o, k, hi, default=0, lo=0):
    n = o.pop(k, default)
    if type(n) is float and n.is_integer():
        n = int(n)
    if type(n) is not int or not lo <= n <= hi:
        raise ValueError(f"{k} must be an integer in {lo}..{hi}")
    return n


def flag(o, k):
    v = o.pop(k, False)
    if type(v) is not bool:
        raise ValueError(k + " must be boolean")
    return int(v)


def actions(items):
    if not isinstance(items, list):
        raise ValueError("expected an action list")
    result = 0
    for name in items:
        result |= 1 << ["mark", "trigger", "pulse"].index(name)
    return result


def step(raw, index, count):
    if not isinstance(raw, dict):
        raise ValueError("expected a watch step")
    s = dict(raw)
    name = s.pop("event", None)
    code = EVENTS.index(name)
    direction = DIRECTIONS.index(s.pop("direction", "any"))
    if not code:
        raise ValueError("missing event")
    a = actions(s.pop("actions", ["trigger"] if index == count else []))
    b = actions(s.pop("on_timeout", []))
    if name == "silence":
        if b:
            raise ValueError("silence uses actions")
        a, b = 0, a
    key = code | a << 5 | direction << 21
    for field, hi, offset, present in (("address",127,8,15), ("endpoint",15,16,20), ("pid",15,24,28)):
        if field in s:
            key |= number(s, field, hi) << offset | (1 << present)
    if name in ("toggle","retry") and (direction not in (1,2) or not (key & 32768)
                                       or not (key & 0xf0000)):
        raise ValueError("specify a known bulk/interrupt endpoint, address and direction")
    key |= flag(s,"consecutive") << 29
    key |= ["all", "any"].index(s.pop("combine","all")) << 30
    times = number(s,"times",65535,1,lo=1)
    dest = number(s,"next",count, index+1 if index<count else 1,lo=1)
    fallback = number(s,"timeout_next",count,1,lo=1)
    control = times | (dest-1)<<16 | (fallback-1)<<18 | b<<20
    lo = number(s,"min_payload",1024)
    hi = number(s,"max_payload",1024,1024)
    if name == "setup" and not lo <= 8 <= hi:
        raise ValueError(f"S{index} SETUP payload is always 8 bytes, use wLength for the request length")
    interval = number(s,"min_ticks",0xffffffff)
    limit = number(s,"max_ticks",0xffffffff)
    timeout = number(s,"timeout_ticks",0xffffffff)
    if (lo>hi or (limit and interval>limit) or (b and not timeout) or
            (name=="silence" and (not timeout or times!=1 or interval or limit))):
        raise ValueError("invalid range or timeout")
    probes = s.pop("windows", [])
    if not isinstance(probes,list) or len(probes)>2 or (key & 1<<30 and len(probes)!=2):
        raise ValueError("expected up to two windows, any requires both")
    if (probes or lo or hi!=1024) and name not in ("setup","data","silence","toggle","retry"):
        raise ValueError("payload match requires a DATA event")
    if name in ("gpio","bus_idle","activity","se0_long","sof","sof_error") and key & 0xff_ff_00:
        raise ValueError("no endpoint for bus events")
    if s:
        raise ValueError("unknown step fields: "+str(sorted(s)))
    windows = [0]*5
    for i, raw_probe in enumerate(probes):
        if not isinstance(raw_probe,dict):
            raise ValueError("expected window")
        p = dict(raw_probe)
        offset = number(p,"offset",1023)
        mask = number(p,"mask",0xffffffff)
        value = number(p,"value",0xffffffff)
        windows[0] |= offset<<(10*i) | flag(p,"not")<<(20+i)
        if p or not mask or value & ~mask or offset+(mask.bit_length()+7)//8 > (min(hi,8) if name=="setup" else hi):
            raise ValueError("invalid match window")
        windows[1+2*i:3+2*i] = [value,mask]
    return [key,control,lo|hi<<11,interval,limit,timeout]+windows


def extension(obj):
    keys = ("steps","pre_ms","stats_ms","stats_only","gpio","monitor")
    if not any(k in obj for k in keys):
        return b""
    steps = obj.pop("steps",[])
    gpio = obj.pop("gpio",{})
    if type(steps) is not list or len(steps)>wire.STEPS or type(gpio) is not dict:
        raise ValueError("expected up to four steps and a GPIO object")
    gpio = dict(gpio)
    edge = ["off","rising","falling"].index(gpio.pop("input","off"))
    pulse = ["off","high","low"].index(gpio.pop("output","off"))
    width = number(gpio,"width_ticks",0xffffffff,60)
    pre = number(obj,"pre_ms",43200000) if "pre_ms" in obj else 0xffffffff
    period = number(obj,"stats_ms",43200000)
    only = flag(obj,"stats_only")
    flags = (0,1,3)[edge] | (0,4,12)[pulse] | (only<<8)
    if gpio or not width:
        raise ValueError("invalid GPIO options")
    if period and period < 10:
        raise ValueError("stats_ms must be 0 or 10..43200000")
    if period and pre != 0xffffffff:
        raise ValueError("pre_ms and stats_ms cannot be enabled together")
    if only and not period:
        raise ValueError("stats_only requires stats_ms")
    if "monitor" in obj:
        pipe = obj.pop("monitor")
        if not period or type(pipe) != dict:
            raise ValueError("monitor requires stats_ms and a pipe")
        pipe = dict(pipe)
        direction = ["out", "in"].index(pipe.pop("direction", None))
        address = number(pipe,"address",127,None)
        ep = number(pipe,"endpoint",15,None)
        period_uf = number(pipe,"period_uf",1023,None)
        if pipe or not ep or not address:
            raise ValueError("monitor needs a configured non-control pipe")
        flags |= 1<<31 | (address | ep<<7 | direction<<11)<<9 | period_uf<<21
    words = [pre,period,flags,width]
    for i,s in enumerate(steps):
        words.extend(step(s,i+1,len(steps)))
    return EXTENSION.pack(*(words+[0]*(wire.EXT_WORDS-len(words))))


def validate(raw, has_trigger):
    pre,period,opts,width,*steps = EXTENSION.unpack(raw)
    if (opts>>31 and (not period or not (opts>>9 & 127) or not (opts>>16 & 15))):
        raise ValueError("invalid monitor pipe")
    if (opts & (240 if opts>>31 else ~271) or not width or period>43200000 or 0<period<10 or
            (opts & 256 and (not period or pre!=0xffffffff))):
        raise ValueError("invalid watch header")
    used = sum(bool(steps[i]) for i in range(0,len(steps),wire.STEP_WORDS))
    armed = False
    for i in range(wire.STEPS):
        k,c,n,low,high,wait,p,v,m,v2,m2 = steps[wire.STEP_WORDS*i:wire.STEP_WORDS*(i+1)]
        if i>=used:
            if any(steps[wire.STEP_WORDS*i:]):
                raise ValueError("noncontiguous watch steps")
            break
        if (not 0 < (k&31) < len(EVENTS) or k>>31 or (k>>21 & 7)>4 or c>>23 or not c&65535
                or (c>>16 & 3)>=used or (c>>18 & 3)>=used or (c>>20 and not wait)
                or not (n&2047)<=n>>11<=1024 or (high and low>high) or p>>22
                or v&~m or v2&~m2 or ((k&128 or c&4194304) and not opts&4)
                or ((k&31)==wire.EV_GPIO and not opts&1) or ((k&31)==wire.EV_SILENCE and not wait)):
            raise ValueError("invalid watch instruction")
        code = k & 31
        if code == wire.EV_SETUP and not (n & 2047) <= 8 <= (n >> 11):
            raise ValueError("SETUP payload range must include 8 bytes")
        if ((k>>30 and not (m and m2)) or (m2 and not m)
                or (code==wire.EV_SILENCE and (k&224 or c&65535!=1 or low or high))
                or (code in (wire.EV_TOGGLE,wire.EV_RETRY) and ((k>>21&7) not in (1,2) or k&0x108000!=0x108000 or not k&0xf0000))
                or ((1<<code) & wire.BUS_EVENTS and k&0xffff00)
                or ((m or n!=1024<<11) and not (1<<code) & wire.PAYLOAD_EVENTS)):
            raise ValueError("inconsistent watch fields")
        for j,mask in enumerate((m,m2)):
            offset = p>>(10*j) & 1023
            if ((not mask and (offset or p>>(20+j)&1)) or
                    offset+(mask.bit_length()+7)//8 > (min(n>>11,8) if code==wire.EV_SETUP else n>>11)):
                raise ValueError("invalid mask bounds")
        armed |= bool(k&64 or c&2097152)
    if (armed and has_trigger) or (pre!=0xffffffff and (pre>43200000 or not (armed or has_trigger))):
        raise ValueError("choose one trigger source, pre_ms requires a trigger")
    if (period and pre!=0xffffffff) or (opts&256 and has_trigger):
        raise ValueError("statistics require streaming, stats_only requires watch triggers")
    return used, armed, period
