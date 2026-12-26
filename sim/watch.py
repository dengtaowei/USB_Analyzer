"""Exercise the synthesized design's byte-level event interface with XSim."""
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
from sim.filter import data, token
from usbana.hardware import encode

POST = "--post" in sys.argv
OUT = ROOT / "build" / ("watch-net" if POST else "watch-sim")
V = Path((ROOT / ".local/vivado").read_text().strip())


def vector(steps, packets, cause, tick, seq, *, end=400, gpio=None, high=0, post=None, fs=False, fast=False, levels=()):
    policy = dict(steps=steps)
    if gpio:
        policy["gpio"]=gpio
    bank = encode(policy)
    words = list(struct.unpack("<48I",bank[72:]))
    ctrl = [post or 0, words[2] | (16 if post is not None else 0), words[3], 0]
    cfg = struct.pack("<48I",*(words[4:]+ctrl))
    stimuli=[0]*end
    for t,p in packets:
        if type(p) is int:
            stimuli[t]=p
            continue
        step=40 if fs else 1
        if fs:
            stimuli[t:t+step*len(p)]=[0x2010]*(step*len(p))
        for i,b in enumerate(p):
            stimuli[t+step*i]=b|256|(512 if i==0 else 0)
        stimuli[t+len(p)*step]=1024
    for first,last,level in levels:
        for i in range(first,last):
            stimuli[i] |= level << 19
    stop=-1 if post is None else tick+post
    return "%x %d %d %d "%(int.from_bytes(cfg,"little"),end,fs,fast)+" ".join("%x"%v for v in stimuli), (cause,tick,seq,stop,high)


def vectors():
    for index, event in enumerate(("reset", "suspend", "resume")):
        yield vector([dict(event=event)], [(20, 1 << (16+index))], 25+index, 20, 0, post=20)
    # tb_watch shortens the shared quiet threshold to 1024 ticks. The
    # first post-wake SOP emits activity before the SOF descriptor at EOP.
    for fs in (False,True):
        wake=[(5,b"\xd2"),(1200,2<<16),(1500,4<<16),(2000,token(0xa5))]
        for names in (("resume","sof"),("suspend","resume","sof"),
                      ("bus_idle","resume","activity","sof"),("activity","sof")):
            steps=[dict(event=e) for e in names]
            yield vector(steps,wake,23+256*(len(names)-1),2000,2,end=2200,post=180,fs=fs,fast=True)
        timed=[dict(event="resume"),dict(event="sof",timeout_ticks=30)]
        yield vector(timed,wake,279,2000,2,end=2200,fs=fs,fast=True)
        yield vector(timed,wake+[(1800,32768)],0,0,0,end=2200,fs=fs,fast=True)
        yield vector(timed,wake[:-1]+[(2000,b"\xd2"),(2120,token(0xa5))],0,0,0,end=2300,fs=fs,fast=True)
        # Drive the physical observer through J -> K -> EOP without
        # injecting any event. Model FS readback while the HS lease is held.
        levels=[(50,1500,1),(1500,1800,2),(1810,2000,1)]
        steps=[dict(event=e) for e in ("suspend","resume","activity","sof")]
        yield vector(steps,[(5,b"\xd2"),(2000,token(0xa5))],791,2000,2,
                     end=2200,fs=fs,fast=True,levels=levels,post=180)
    yield vector([dict(event=e) for e in ("reset","bus_idle","se0_long","sof")],
                 [(5,b"\xd2"),(2000,token(0xa5))],791,2000,2,end=2200,fs=True,
                 fast=True,levels=[(50,80,1),(1900,2000,1)])
    if not POST:
        # Production QUIET/REVERT/LEVEL/SETTLE, with no synthetic bus hits.
        for fs in (False,True):
            steps=[dict(event=e) for e in ("suspend","resume","sof")]
            yield vector(steps,[(5,b"\xd2"),(204000,token(0xa5))],535,204000,2,
                         end=204200,fs=fs,post=180,
                         levels=[(50,201000,1),(201000,203960,2),(203970,204000,1)])
    t=token(0x69)
    d=data(b"ABCDEF")
    bad=d[:-1]+bytes([d[-1]^1])
    for event,no,packet in [("pid_error",2,b"\x00"),("crc16",4,bad),("crc5",3,b"\x69\0\0"),
                            ("length_error",6,b"\x69\x01"),("stall",8,b"\x1e")]:
        yield vector([dict(event=event)],[(20,packet)],no,20,1)
    yield vector([dict(event="rx_error")],[(12,t),(15,1024|2048)],5,12,1)
    yield vector([dict(event="response_timeout", endpoint=1)],[(12,t)],14,77,0)
    nak=dict(event="nak",direction="in",endpoint=1,consecutive=True,times=3)
    rows=[(10,t),(30,b"\x5a"),(50,t),(70,b"\x5a")]
    yield vector([nak],rows,0,0,0)
    yield vector([nak],rows+[(90,t),(110,b"\x5a"),(130,t),(150,b"\x5a")],7,110,6,post=40)
    yield vector([nak],rows+[(90,t),(110,b"\x1e"),(130,t),(150,b"\x5a")],0,0,0)
    yield vector([nak],rows+[(80,32768),(130,t),(150,b"\x5a")],0,0,0)
    yield vector([dict(event="silence",timeout_ticks=120,endpoint=1)],[(10,t),(35,d)],0x40f,155,0)
    for lo,want in [(79,True),(80,True),(81,False)]:
        yield vector([dict(event="data",min_ticks=lo,max_ticks=81)],[(30,d),(110,d)],
                     11 if want else 0,110 if want else 0,2 if want else 0)
    setup=token(0x2d,addr=0,ep=0)
    steps=[dict(event="setup",windows=[dict(mask=65535,value=0x900)]),
           dict(event="nak",times=2,timeout_ticks=200)]
    yield vector(steps,[(12,setup),(34,data(b"\0\x09"+bytes(6))),(80,t),(100,b"\x5a"),(150,t),(175,b"\x5a")],263,175,6)
    for n,want in [(6,True),(5,False)]:
        windows=[dict(mask=0xffffffff,value=0x44434241),dict(offset=5,mask=255,value=0,**{"not":True})]
        yield vector([dict(event="data",windows=windows)],[(20,data(b"ABCDEF"[:n]))],11 if want else 0,20 if want else 0,1 if want else 0)
    yield vector([dict(event="gpio",actions=["mark","pulse","trigger"])],
                 [(20,16384),(21,16384)],19,21,0,gpio=dict(input="rising",output="high",width_ticks=8),high=8)
    yield vector([dict(event="toggle",direction="in",address=7,endpoint=1)],
                 [(10,t),(30,d),(55,b"\xd2"),(100,t),(120,d)],20,120,5)
    yield vector([dict(event="retry",direction="in",address=7,endpoint=1)],
                 [(10,t),(30,d),(100,t),(120,d)],21,120,4)


    # The response timeout starts at the token, not at the previous DATA SOP.
    big=data(bytes(512))
    pipe=dict(direction="in",address=7,endpoint=1)
    full=[(10,t),(30,big),(560,b"\xd2"),(582,t),(600,d)]
    yield vector([dict(event="ack",**pipe)],full,9,560,3,end=680)
    yield vector([dict(event="toggle",**pipe)],full,20,600,5,end=680)
    yield vector([dict(event="retry",**pipe)],full,0,0,0,end=680)
    yield vector([dict(event="response_timeout")],[(10,t),(75,b"\x5a")],14,75,0)
    windows=[dict(mask=255,value=65),dict(offset=8,mask=255,value=0,**{"not":True})]
    for b,want in [(b"A",True),(b"B",False),(b"",False)]:
        yield vector([dict(event="data",combine="any",windows=windows)],[(12,data(b))],
                     11 if want else 0,12 if want else 0,1 if want else 0)
    cbw=bytearray(31)
    cbw[:4]=b"USBC"
    cbw[15]=40
    from usbana.hardware import PRESETS
    for opcode in (40,42):
        cbw[15]=opcode
        yield vector(PRESETS["cbw"]["steps"],[(10,token(0xe1)),(31,data(cbw))],
                     11 if opcode==40 else 0,31 if opcode==40 else 0,2 if opcode==40 else 0)
    yield vector([dict(event="stall",timeout_ticks=40,on_timeout=["mark","trigger"])],[],1032,40,0)
    yield vector([dict(event="ack",actions=["mark","trigger","pulse"])],
                 [(20,b"\xd2")],9,20,1,gpio=dict(output="high",width_ticks=13),high=13)


    # FS PID timestamps, with RXCMDs between valid bytes. No device-specific profile.
    fs_request=data(bytes.fromhex("8006000100001200"))
    read=[(20,setup),(220,fs_request),(740,b"\xd2")]
    yield vector([dict(event="setup",windows=[dict(mask=65535,value=0x680)]),
                  dict(event="ack",direction="setup",endpoint=0)],read,265,740,3,fs=True,end=900)
    yield vector([dict(event="response_timeout")],read,0,0,0,fs=True,end=900)
    yield vector([dict(event="response_timeout")],[(20,t)],14,276,0,fs=True)
    for dt,ok in ((149,False),(150,True),(200,True),(255,True),(256,False)):
        yield vector([dict(event="nak",**pipe)],[(20,t),(20+dt,b"\x5a")],
                     7 if ok else 0,20+dt if ok else 0,2 if ok else 0,fs=True)
    for number,want in [(1,False),(2,True)]:
        yield vector([dict(event="sof_error")],[(10,token(0xa5,0,0)),(60010,token(0xa5,number,0))],
                     13 if want else 0,60010 if want else 0,2 if want else 0,end=60200,fs=True)


def main():
    OUT.mkdir(exist_ok=True,parents=True)
    cases=list(vectors())
    (OUT/"watch.in").write_text("".join(line+"\n" for line,_ in cases))
    def call(tool,*args):
        subprocess.run([str(V/(tool+".bat"))]+list(args),cwd=str(OUT),check=True)
    rtl=ROOT/"rtl/filter"
    files = ["usb_data_evidence"]
    libs = []
    if POST:
        call("vivado","-mode","batch","-nojournal","-source",str(ROOT/"sim/watch_post.tcl"))
        call("xvlog","post.v",str(V.parent/"data/verilog/src/glbl.v"))
        libs = ["-L","unisims_ver","glbl"]
    else:
        files.extend(["uba_contract","watch_events","watch_step","watch_engine"])
    call("xvlog","-sv",*[str(rtl/(n+".sv")) for n in files],str(ROOT/"rtl/frontend/bus_monitor.sv"),str(ROOT/"sim/tb_watch.sv"))
    call("xelab","tb_watch",*libs,"-s","w","-timescale","1ns/1ps")
    call("xsim","w","-runall")
    results=(OUT/"watch.out").read_text().splitlines()
    assert len(results)==len(cases)
    for i,((_,want),line) in enumerate(zip(cases,results)):
        bits,stop,high=line.split()
        c,t,s=struct.unpack("<IQQ",int(bits,16).to_bytes(64,"little")[:20])
        got=c,t,s,int(stop),int(high)
        assert got==want,(i,got,want)
    print("WATCH PASS",len(cases))


if __name__=="__main__":
    main()
