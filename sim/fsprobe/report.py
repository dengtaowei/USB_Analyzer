"""Inspect an immutable trigger window. No PID repair, no input payload output."""
from itertools import groupby
from pathlib import Path
import sys

TRIGGER=1535


def load(path):
    lines=Path(path).read_text().splitlines()
    head=lines[0].split() if lines else []
    if not head or head[0]!="PRB" or lines[-1]!="ENDPRB":
        raise ValueError("incomplete trace")
    a=[]
    for row in lines[1:-1]:
        parts=row.split()
        if parts[0]!="T":
            raise ValueError("bad row")
        for pair in parts[1:]:
            n,w=(int(x,16) for x in pair.split("."))
            if not 1<=n<=2048 or not 0<=w<1<<30 or len(a)+n>2048:
                raise ValueError("bad run")
            a.extend([w]*n)
    if len(a)!=2048 or not a[TRIGGER]&(1<<27):
        raise ValueError("trigger alignment")
    return head,a


def inspect(words,shift=0,hold=True):
    packets=[]
    cmd10=[]
    rxerror=[]
    commands=[]
    first=None
    prev=False
    for i,w in enumerate(words):
        pins=(w>>shift)&1023
        tick=i-TRIGGER
        d,n,b=bool(pins&512),bool(pins&256),pins&255
        if d and prev and n:
            if first is None:
                first=tick
                payload=[]
            payload.append((tick,b))
        cmd=d and prev and not n
        if cmd:
            ev=(b>>4)&3
            commands.append((tick,b))
            if ev==2:
                cmd10.append(tick)
            if ev==3:
                rxerror.append(tick)
        if first is not None and (not d or (cmd and (ev==0 or (ev==2 and not hold)))):
            packets.append((first,tick,payload))
            first=None
        prev=d
    return packets,cmd10,rxerror,commands


def analyze(path,detail=False):
    h,words=load(path)
    print(h[0],Path(path).name,"cfg,PHY,ifc,line,trigger",*h[1:6],
          "bad,disc,split,diff,packets,rxerr,orphan",*h[6:])
    p,cmd10,rxerror,cmd=inspect(words)
    legacy=inspect(words,hold=False)[0]
    early=inspect(words,10)
    bad_data=[i-TRIGGER for i,w in enumerate(words) if w>>20&3 and (w^(w>>10))&1023]
    print("cmd10",len(cmd10),"rxerr",len(rxerror),"sample_diff",len(bad_data),
          "same_frames",p==early[0],"same_boundary",legacy==p)
    for start,end,payload in p:
        tag=" ".join("%02X"%b for _,b in payload[:3 if len(payload)==3 else 1])
        print("%+5d..%+5d  %s  n=%d"%(start,end,tag,len(payload)))
    if detail:
        print("pin history near trigger, cycle offset, width, DIR NXT DATA, early")
        k=0
        for val,g in groupby(words,lambda w:w&0xfffff):
            n=sum(1 for _ in g)
            if -240<=k-TRIGGER<=155:
                print("%+4d %3d  %03X %03X"%(k-TRIGGER,n,val&1023,val>>10))
            k+=n


if __name__=="__main__":
    for file in sys.argv[1:]:
        if file!="--detail":
            analyze(file,"--detail" in sys.argv)
