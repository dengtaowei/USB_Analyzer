"""Host rearm. Each segment owns an independent verified archive and run ID."""
import json
import time
import warnings
from .live import record
from ..hardware import BANK_BYTES, EDIT_OFFSET, encode, effects


def reload_policy(path, bank):
    if not bank or len(bank)!=BANK_BYTES:
        raise ValueError("reload requires an extended policy")
    seen = [bank]
    last = [None]
    def update():
        try:
            stat = path.stat()
            stamp = (stat.st_mtime_ns, stat.st_size)
            if stamp == last[0]:
                return
            if stat.st_size > 65536:
                raise ValueError("hardware policy exceeds 64 KiB")
            new = encode(json.loads(path.read_text(encoding="utf-8-sig")))
            last[0] = stamp
            if new == seen[0]:
                return
            if len(new)!=BANK_BYTES or new[:EDIT_OFFSET]!=bank[:EDIT_OFFSET] or effects(new).watch != effects(bank).watch:
                raise ValueError("only watch steps can change during capture")
        except (OSError, ValueError) as exc:
            warnings.warn("ignoring hardware update: %s" % exc)
            return
        seen[0]=new
        return new
    return update


def record_series(link,target,run,ms,count=1,test=False,observer=None,profile=None,bank=None,path=None,speed="hs"):
    if count == 1:
        return record(link,target,run,ms,test,observer,profile,bank,reload_policy(path,bank) if path else None,speed=speed)
    if not 2<=count<=10000 or run<1 or run+count>2**64 or test or observer or path or bank is None:
        raise ValueError("invalid segment request")
    manifest = target.with_suffix(".segments.jsonl")
    names = [target.with_name("%s-%04d%s"%(target.stem,i+1,target.suffix)) for i in range(count)]
    if any(p.exists() or p.with_suffix(p.suffix+".partial").exists() for p in names):
        raise ValueError("segment already exists")
    with manifest.open("x",encoding="utf8") as f:
        previous = None
        for i,name in enumerate(names):
            start=time.monotonic()
            result=record(link,name,run+i,ms,profile=profile,bank=bank,speed=speed)
            end=time.monotonic()
            result.update(segment=i+1,file=name.name,host_start=start,host_end=end,
                          rearm_s=None if previous is None else start-previous)
            previous=end
            f.write(json.dumps(result)+"\n")
            f.flush()
    return dict(segments=count,manifest=str(manifest))
