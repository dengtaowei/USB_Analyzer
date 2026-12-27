"""Exercise the actual ULPI -> FILTER -> HP pages -> PS C -> UBA2 path locally.
With --source replay a contiguous range of high-speed RAW packets, retaining
inter-packet timing. Stimulus and outputs in build/filter-sim can contain media.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import struct
from itertools import islice

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from usbana.io.blocks import read
from usbana.io.pairs import valid_delay
from usbana.model import Packet, Notice
from usbana.hardware import encode
from usbana.pipeline import analyze
from usbana.core.usb import CRC, decode


def token(pid, addr=7, ep=1):
    bits = addr | ep << 7
    crc = 31
    for i in range(11):
        crc = (crc >> 1) ^ (20 if (crc ^ (bits >> i)) & 1 else 0)
    return struct.pack("<BH", pid, bits | (crc ^ 31) << 11)


def data(body, pid=0xc3):
    crc = 65535
    for b in body:
        crc = (crc >> 8) ^ CRC[(crc ^ b) & 255]
    return bytes([pid])+body+struct.pack("<H", crc ^ 65535)


def synthetic(repeat=60):
    tick = 40
    rows = []
    compact, sliced = set(), set()

    def emit(raw, dt=0, err=False):
        nonlocal tick
        if rows:
            tick += dt or len(rows[-1].raw)+30
        rows.append(Packet(len(rows)+1, tick, raw, 2, err))

    def pair(tok, resp, want=None, dt=32, err=False):
        emit(tok)
        emit(resp, dt, err)
        if want is not None:
            want.add(len(rows))

    it, ot, ping = token(0x69), token(0xe1, ep=2), token(0xb4, ep=0)
    full = data(bytes(range(256))*4)
    for _ in range(repeat):
        pair(it, b"\x5a", compact)
        pair(ping, b"\x5a", compact)
        pair(it, full, sliced)
        pair(ot, data(bytes(range(64)), 0x0f), sliced)
        pair(it, data(bytes(range(65)), 0x87), sliced)
        pair(it, data(bytes(range(97)), 0x4b), sliced)
        emit(b"\xd2")
    pair(it, full[:-1]+bytes([full[-1]^1]))
    pair(it, full, err=True)
    pair(it, full, dt=65)
    pair(it, data(bytes(63)))
    pair(it, data(bytes(1025)))
    pair(it, data(b"\x00\x40"+bytes(120)))
    pair(it, b"\x1e")
    pair(it, b"\x5a", err=True)
    pair(it, b"\x5a", dt=200)
    pair(it, data(b""))
    pair(it[:-1]+bytes([it[-1]^8]), full)
    pair(token(0x69, ep=0), full)
    pair(token(0x69, ep=6), full)
    pair(token(0x69, addr=8), full)
    pair(token(0xe1), full)
    pair(token(0x2d), full)
    emit(b"\x78\x00\x00\x00")
    pair(it, full)
    emit(it)  # STOP with an undecided token
    return rows, compact, sliced


def rule_vectors():
    # Overlap, precedence, arbitrary offsets, byte holes, inclusive limits,
    # short DATA and PID-dependent behavior. Use deliberately disjoint addresses.
    spec = {"in_nak": True, "rules": [
        dict(action="keep", direction="in", endpoints=[1], offset=21, mask=128, value=128),
        dict(action="trigger", direction="setup", offset=1, mask=255, value=6),
        dict(action="slice", direction="in", endpoints=[1], address=7, pids=["DATA1"],
             min_payload=64, max_payload=80, offset=19, mask=0xff00ffff, value=0xfe001234),
        dict(action="slice", direction="out", endpoints=[2, 15], offset=1023, mask=255, value=61)]}
    rows = []
    def emit(raw, dt=None, err=False):
        t = 40 if not rows else rows[-1].ticks + (dt or len(rows[-1].raw)+30)
        rows.append(Packet(len(rows)+1,t,raw,2,err))

    def pair(tok, body, pid=0x4b, err=False, dt=32, corrupt=False):
        emit(tok)
        raw = data(body,pid)
        if corrupt:
            raw = raw[:-1] + bytes([raw[-1]^1])
        emit(raw,dt,err)

    it, ot, setup = token(0x69), token(0xe1,ep=15), token(0x2d,addr=0,ep=0)
    request = bytes.fromhex("80 06 00 01 00 00 12 00")
    pair(setup, request, 0xc3, corrupt=True)
    pair(setup, request, 0xc3, err=True)
    pair(setup, request, 0xc3, dt=65)
    pair(setup, request, 0xc3)
    pair(setup, request, 0xc3)
    emit(it)
    emit(bytes([0x5a]),32)
    body = bytes(19) + bytes.fromhex("34 12 55 fe") + bytes(80)
    for n in (63,64,65,80,81):
        pair(it,body[:n])
    pair(it,bytes(19)+bytes.fromhex("34 12 d5 fe")+bytes(41))
    pair(it,body[:64],0xc3)
    pair(it,body[:64],err=True)
    pair(it,body[:64],corrupt=True)
    pair(it,body[:64],dt=65)
    pair(it,bytes(19)+bytes.fromhex("34 12 55 ff")+bytes(41))
    pair(token(0x69,addr=8),body[:64])
    pair(token(0x69,ep=2),body[:64])
    pair(ot,bytes(1023)+bytes([61]),0x0f)
    pair(ot,bytes(1023))
    pair(ot,bytes(1024))
    emit(it)
    return spec,rows


def expected_rules(spec,rows):
    compact,sliced,mark=set(),set(),None
    for i,(t,r) in enumerate(zip(rows,rows[1:]),2):
        a,b=decode(t),decode(r)
        if not a.good or not b.good or not valid_delay(t.speed,r.ticks-t.ticks):
            continue
        if i>=3 and rows[i-3].raw[0]==0x78:
            continue
        if b.pid=="NAK" and a.pid in ("IN","PING") and spec.get(a.pid.lower()+"_nak"):
            if spec.get("poll_address",0) in (0,a.addr):
                compact.add(i)
        if b.payload is None or a.pid not in ("IN","OUT","SETUP") or len(b.payload)>1024:
            continue
        for j,rule in enumerate(spec.get("rules", []),1):
            act=rule["action"]
            d=rule.get("direction","both")
            if d!=a.pid.lower() and not (d=="both" and a.pid in ("IN","OUT")):
                continue
            if a.ep not in rule.get("endpoints",[0]) or rule.get("address",0) not in (0,a.addr):
                continue
            if b.pid not in rule.get("pids",["DATA0","DATA1","DATA2","MDATA"]):
                continue
            if a.pid=="SETUP" and (b.pid!="DATA0" or len(b.payload)!=8):
                continue
            if not rule.get("min_payload",64 if act=="slice" else 0)<=len(b.payload)<=rule.get("max_payload",1024):
                continue
            off,mask=rule.get("offset",0),rule.get("mask",0)
            if off+(mask.bit_length()+7)//8>len(b.payload):
                continue
            if int.from_bytes(b.payload[off:off+4],"little")&mask!=rule.get("value",0):
                continue
            if act=="slice" and a.addr and a.ep:
                sliced.add(i)
            if act=="trigger" and mark is None:
                mark=(i-1,t.ticks-rows[0].ticks,"TRIG#%d"%j)
            break
    return compact,sliced,mark


def polling(fs):
    rows = []
    def add(t, raw, err=False):
        rows.append(Packet(len(rows)+1, t, raw, 1 if fs else 2, err))
    delay = 200 if fs else 32
    groups = 12 if fs else 85
    for i in range(groups):
        t = 40+i*(60000 if fs else 7500)
        add(t, token(0xa5,i if fs else i//8,0))
        for j in range(3):
            a=t+500*(j+1)
            add(a,token(0x69 if fs or j!=2 else 0xb4,7,j+1))
            add(a+delay,b"\x5a")
    # A control poll, a successful read, STALL, corrupt NAK and one solitary pair.
    for j,(ep,r) in enumerate([(0,b"\x5a"),(1,data(b"read")),(3,b"\x1e"),
                              (2,b"\x5a"),(3,b"\x5a")]):
        a=t+3000+1000*j
        add(a,token(0x69,7,ep))
        add(a+delay,r,j==3)
        if j==1: add(a+delay+400,b"\xd2")
    # Explicit EP0 SETUP and status, followed by five distinct pipes.
    a=t+9000
    add(a,token(0x2d,0,0))
    add(a+delay,data(bytes.fromhex("8006000100001200")))
    add(a+delay+600,b"\xd2")
    for j in range(5):
        b=a+1500+j*500
        add(b,token(0x69,8+j,2))
        add(b+delay,b"\x5a")
    # OUT data followed by a NAK must remain visible for retry analysis.
    add(a+5000,token(0xe1,9,2))
    add(a+5000+delay,data(b"retry"))
    add(a+5000+delay+500,b"\x5a")
    return rows,groups


def check_polling(rows,got,groups):
    offset=got[0].ticks-rows[0].ticks
    pairs=compact=0
    expected=1
    for p in got:
        assert p.seq==expected
        assert p.ticks==rows[p.seq-1].ticks+offset
        if isinstance(p,Packet):
            q=rows[p.seq-1]
            assert p.raw==q.raw and p.rx_error==q.rx_error and not p.original
            compact+=int(p.packed_nak)
            expected+=1
            continue
        d=p.detail
        omitted=rows[p.seq-1:d.last_seq]
        assert omitted[-1].ticks+offset==d.last_tick
        samples={}
        it=iter(omitted)
        for q in it:
            if q.raw[0]==0xa5: continue
            assert q.raw[0] in (0x69,0xb4)
            r=next(it)
            assert r.raw==b"\x5a" and not r.rx_error
            k=(int.from_bytes(q.raw[1:],"little")&2047) | ((q.raw[0]==0xb4)<<11)
            assert k>>7&15
            samples.setdefault(k,[]).append(q.ticks+offset)
        for row in d.polls:
            a=samples.pop(row.key)
            steps=[y-x for x,y in zip(a,a[1:])] or [0]
            assert tuple(row[1:])==(len(a),a[0],a[-1],min(steps),max(steps))
        assert not samples
        pairs+=d.nak_pairs
        expected=d.last_seq+1
    assert expected==len(rows)+1 and pairs==groups*3+4 and compact==3,(pairs,groups,compact)
    print("Verified %d packets, %d summarized polling pairs, control/data/errors intact" % (len(rows),pairs))


def run():
    ap = argparse.ArgumentParser()
    ap.add_argument("--smart",action="store_true",help="interleaved poll summary with SOF and protected control traffic")
    ap.add_argument("--fs",action="store_true",help="sparse full-speed ULPI cycles")
    ap.add_argument("--source", type=Path)
    ap.add_argument("--first", type=int, default=1)
    ap.add_argument("--count", type=int, default=500)
    ap.add_argument("--vivado", type=Path)
    ap.add_argument("--cc", default=os.getenv("CC", "gcc"))
    ap.add_argument("--work", type=Path, help="isolated simulation directory")
    ap.add_argument("--priority", action="store_true", help="exercise four ordered FILTER rules")
    ap.add_argument("--hardware", type=Path, help="FILTER rules for a RAW source, no SOF/LPM folding")
    ap.add_argument("--reuse", action="store_true")
    ap.add_argument("--post", action="store_true", help="synthesize and test the gate-level commit stage")
    args = ap.parse_args()
    variant = "filter"
    out = args.work.resolve() if args.work else ROOT/"build"/(variant+("-net" if args.post else "-sim"))
    out.mkdir(parents=True, exist_ok=True)
    v = args.vivado or Path((ROOT/".local/vivado").read_text().strip())
    spec = json.loads((ROOT/"examples/stream.json").read_text())
    if args.smart:
        if args.source or args.hardware or args.priority:
            ap.error("--smart generates its own test traffic and rule set")
        spec=dict(sof=True,in_nak=True,ping_nak=True,nak_summary_ms=10)
        rows,groups=polling(args.fs)
    elif args.source:
        with args.source.open("rb") as stream:
            trace = read(stream)
            assert trace.hz == 60000000 and trace.version == 1
            rows = list(islice(trace.records, args.first-1, args.first-1+args.count))
        assert rows and all(isinstance(p, Packet) and p.speed == (1 if args.fs else 2) for p in rows)
        if args.hardware:
            spec=json.loads(args.hardware.read_text(encoding="utf-8-sig"))
        assert not spec.get("sof") and not spec.get("lpm")
        compact,sliced,mark=expected_rules(spec,rows)
    elif args.hardware:
        ap.error("--hardware requires --source")
    elif args.fs:
        spec={"in_nak":True, "rules":[dict(action="trigger",direction="setup",mask=65535,value=0x680),
              dict(action="slice",direction="in",endpoints=[3],min_payload=64)]}
        samples=[(40,token(0x2d,0,0)),(240,data(bytes.fromhex("8006000100001200"))),(760,b"\xd2")]
        for dt in (149,150,200,255,256):
            tick=samples[-1][0]+500
            samples.extend([(tick,token(0x69)),(tick+dt,b"\x5a")])
        for n in (64,192,1023):
            tick=samples[-1][0]+len(samples[-1][1])*40+500
            samples.extend([(tick,token(0x69,9,3)),(tick+200,data(bytes(n)))])
        rows=[Packet(i,t,p,1) for i,(t,p) in enumerate(samples,1)]
        compact,sliced,mark=expected_rules(spec,rows)
    elif args.priority:
        spec,rows=rule_vectors()
        compact,sliced,mark=expected_rules(spec,rows)
    else:
        spec["poll_address"]=7
        spec["rules"][0]["address"]=7
        spec["rules"].append(dict(spec["rules"][0],direction="out",endpoints=[2]))
        rows, compact, sliced = synthetic(1 if args.post else 60)
        mark=None

    with (out/"stim.txt").open("w") as f:
        bank=encode(spec)
        # PS consumes post_ms locally, retain the existing slot offsets.
        flags=int.from_bytes(bank[:4], "little")
        packed=(flags>>11)<<523 | (int.from_bytes(bank[8:72], "little") << 11) | (flags & 2047)
        print("%x %d" % (packed,args.fs), file=f)
        last = rows[0].ticks-40
        for p in rows:
            print(p.ticks-last, len(p.raw), int(p.rx_error),
                  " ".join("%02x" % b for b in p.raw), file=f)
            last = p.ticks
    def call(*cmd, **kw):
        subprocess.run([str(a) for a in cmd], cwd=str(out), check=True, **kw)
    exe = out/("pages.exe" if os.name == "nt" else "pages")
    if not args.reuse:
        call(args.cc, "-O2", "-std=c11", "-I"+str(ROOT/"ps/include"),
             ROOT/"ps/src/uba_pages.c", ROOT/"ps/test/idle_pages.c", "-o", exe)
        files = ["rtl/frontend/ulpi_rx.sv", "rtl/filter/payload_probe.sv", "rtl/filter/usb_data_evidence.sv",
                 "rtl/dma/packet_encoder.sv","rtl/dma/stream_encoder.sv"]
        libs = []
        if args.post:
            call(v/"vivado.bat", "-mode", "batch", "-nojournal", "-source", ROOT/"sim/filter_post.tcl")
            call(v/"xvlog.bat", "post.v", v.parent/"data/verilog/src/glbl.v")
            libs = ["-L","unisims_ver","glbl"]
        else:
            files.extend(["rtl/filter/uba_contract.sv","rtl/filter/hs_idle_policy.sv","rtl/filter/data_rules.sv", "rtl/filter/transaction_match.sv",
                          "rtl/filter/capture_policy.sv","rtl/filter/poll_summary.sv","rtl/filter/filter_commit.sv"])
        call(v/"xvlog.bat", "-sv", *[ROOT/x for x in files+["sim/tb_filter.sv"]])
        call(v/"xelab.bat", "tb_filter", *libs, "-timescale", "1ns/1ps", "-s", "flt")
    with (out/"run.log").open("wb") as f:
        call(v/"xsim.bat", "flt", "-runall", stdout=f, stderr=subprocess.STDOUT)
    assert "FILTER PASS" in (out/"run.log").read_text(errors="replace")
    with (out/"pages.txt").open("rb") as f, (out/"result.uba").open("wb") as g:
        call(exe, "fs" if args.fs else "hs", stdin=f, stdout=g)
    with (out/"result.uba").open("rb") as f:
        got = list(read(f).records)
    if args.smart:
        return check_polling(rows,got,groups)
    notices=[p for p in got if isinstance(p,Notice)]
    got=[p for p in got if isinstance(p,Packet)]
    markers=[(p.seq,p.ticks-got[0].ticks,p.detail) for p in notices]
    assert markers==([mark] if mark else []), (markers,mark)
    if mark:
        print("Trigger",mark)
    assert len(rows) == len(got), (len(rows), len(got))
    for i, (p,q) in enumerate(zip(rows,got),1):
        assert q.speed==p.speed and q.seq==i and q.ticks-got[0].ticks==p.ticks-rows[0].ticks, i
        assert q.packed_nak == (i in compact) and bool(q.original) == (i in sliced), i
        assert q.wire_size == len(p.raw) and q.rx_error == p.rx_error, i
        if q.original:
            assert q.raw==p.raw[:15] and q.suffix==p.raw[-16:-2], i
        else:
            assert q.raw==p.raw, i
    print("Verified %d packets, %d NAK pairs, %d sliced DATA" % (len(rows),len(compact),len(sliced)))
    with (out/"result.uba").open("rb") as f:
        print(json.dumps(analyze(read(f))))


if __name__ == "__main__":
    run()
