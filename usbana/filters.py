"""Packet rules. Pure matching only. No reader, output or USB state mutation."""
from typing import NamedTuple

ALLOWED = {
    "pid": str, "token": str, "addr": int, "ep": int,
    "length": int, "check": str, "rx_error": bool, "frame": int
}
LIMITS = {"addr": 127, "ep": 15, "length": 65535, "frame": 2047}


class Rule(NamedTuple):
    name: str
    terms: tuple
    pattern: tuple
    offset: int

    def matches(self, event):
        values = dict(pid=event.pid, token=event.token, addr=event.addr, ep=event.ep,
                      check=event.check, rx_error=event.packet.rx_error, frame=event.frame,
                      length=None if event.payload is None else len(event.payload))
        for key, expected in self.terms:
            if values[key] is None or values[key] not in expected:
                return False
        if self.pattern:
            payload = event.payload
            if payload is None or self.offset + len(self.pattern) > len(payload):
                return False
            return all(b is None or b == payload[self.offset+i] for i, b in enumerate(self.pattern))
        return True


def compile_rules(spec):
    if not isinstance(spec, list):
        raise ValueError("expected a JSON array of rules")
    rules = []
    for r in spec:
        if not isinstance(r, dict) or set(r) - {"name", "where", "bytes", "offset"}:
            raise ValueError("invalid rule keys")
        name, where = r.get("name"), r.get("where", {})
        if not isinstance(name, str) or not name or any(x.name == name for x in rules):
            raise ValueError("missing or duplicate rule name")
        if not isinstance(where, dict):
            raise ValueError("where must be an object")
        terms = []
        for k, v in where.items():
            choices = v if isinstance(v, list) else [v]
            if k not in ALLOWED or not choices or any(type(x) is not ALLOWED[k] for x in choices):
                raise ValueError("invalid predicate: %s" % k)
            if k in LIMITS and any(not 0 <= x <= LIMITS[k] for x in choices):
                raise ValueError("out of range: %s" % k)
            terms.append((k, frozenset(choices)))
        offset, pattern = r.get("offset", 0), r.get("bytes", "")
        if type(offset) is not int or offset < 0 or not isinstance(pattern, str):
            raise ValueError("bad payload offset/pattern")
        chunks = pattern.split()
        if (not chunks and ("offset" in r or "bytes" in r or not terms)) or any(
                x != "??" and (len(x) != 2 or any(c not in "0123456789abcdefABCDEF" for c in x))
                for x in chunks):
            raise ValueError("expected bytes such as '55 53 ?? 43'")
        rules.append(Rule(name, tuple(terms), tuple(None if x == "??" else int(x,16) for x in chunks), offset))
    return tuple(rules)
