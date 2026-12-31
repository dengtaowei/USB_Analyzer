"""Read-only independent reference for *raw* WinUSB, HID and control samples.

Run from the project root with python -m tests.analyzer_samples or set PYTHONPATH=.
No historical reports, CSVs or app logs are read. Only the test uses this reader.
"""
import argparse
import collections
import json
from pathlib import Path
import struct
import subprocess
import zlib

from desktop.analyzer_mcp import Client


def packets(path):
    raw = (subprocess.check_output(["zstd", "-dc", "--", str(path)]) if path.suffix == ".zst"
           else path.read_bytes())
    pos = block = 0
    done = False
    while pos < len(raw):
        header = raw[pos:pos+64]
        magic, _, size, _, index, hz, length, count, _, _, flags, crc = struct.unpack("<4sHHQQQIIQQII", header)
        assert not done and index == block and size == 64 and magic in (b"UBA1", b"UBA2")
        pos += size
        end = pos + length
        assert zlib.crc32(header[:60] + raw[pos:end]) == crc
        for _ in range(count):
            tick, seq, kind, _, _, n, _ = struct.unpack_from("<QQBBHHH", raw, pos)
            pos += 24
            if kind == 0:
                yield seq, tick, raw[pos:pos+n], hz
            pos += (n+7) & ~7
        assert pos == end
        block += 1
        done = bool(flags & 1)
    assert done


def transactions(path):
    rows = iter(packets(path))
    for seq, tick, raw, hz in rows:
        if raw[0] not in (0xe1, 0x69, 0xb4):
            continue
        key = int.from_bytes(raw[1:3], "little")
        addr, ep = key & 127, key >> 7 & 15
        last, stop, data, _ = next(rows)
        assert last == seq+1
        body = None
        if data[0] in (0xc3, 0x4b):
            body = data
            last, stop, data, _ = next(rows)
            assert last == seq+2
        assert data[0] in (0xd2, 0x5a, 0x96, 0x1e)
        yield (addr, ep, raw[0]), (seq, tick, last, stop, body, data[0], hz)


def bulk_runs(path):
    out = collections.defaultdict(list)
    for (addr, ep, token), record in transactions(path):
        if token == 0xe1 and ep:
            out[(addr, ep)].append(record)
    key = max(out, key=lambda k: len(out[k]))
    source = out[key]
    boundaries = [0] + [i for i, r in enumerate(source[1:], 1) if r[1]-source[i-1][3] > r[-1]/100]
    for start, end in zip(boundaries, boundaries[1:]+[len(source)]):
        rows = source[start:end]
        accepted = previous = None
        size = success = naks = retries = 0
        for _, _, _, _, payload, reply, hz in rows:
            assert payload is not None
            retries += previous == payload
            previous = None
            if reply == 0x5a:
                naks += 1
                previous = payload
            elif reply in (0xd2, 0x96) and accepted != payload[0]:
                size += len(payload)-3
                success += 1
                accepted = payload[0]
        yield dict(address=key[0], endpoint=key[1], direction="OUT", first=rows[0][0], last=rows[-1][2]), dict(
            payload_bytes=size, success_packets=success, out_nak=naks, retries=retries,
            mib_s=size*hz/(rows[-1][3]-rows[0][1])/1048576)


def check(client, sdk, live):
    def call(op, **kw):
        r = client.call(op, kw)
        if r.get("status") == "running":
            r = client.call("task_wait", dict(task_id=r["task_id"], timeout_ms=120000))
            assert r["status"] == "done", r.get("error")
            return r["result"]
        assert "error" not in r, r
        return r

    session = call("session_create", goal="独立核对 WinUSB 与 HID 原始报文")["session_id"]

    def load(path):
        return call("archive_open", path=str(path.resolve()), session_id=session)["archive_id"]

    if live:
        archive_id = load(live)
        for suffix, expected in [("41 00", [1362]), ("?? ??", [1173, 1362, 1531])]:
            pattern = "21 09 00 02 00 00 "+suffix
            hits = call("control_transfer", archive_id=archive_id, pattern=pattern)["rows"]
            actual = [row["seq"] for row in hits]
            assert actual == expected
            print(pattern, actual)
        assert [x["status"] for x in hits] == ["OK", "STALL", "OK"]
    inputs, checks = [], []
    for version in ("base", "final"):
        path = sdk/"win_dma.rz1mlyWp"/f"w160rx16384k64{version}.uba.zst"
        archive_id = load(path)
        for i, (params, metrics) in enumerate(bulk_runs(path)):
            inputs.append(dict(archive_id=archive_id, label=f"{version} {i+1}", request_bytes=65536, **params))
            checks.append(metrics)
    result = call("capture_compare", session_id=session, inputs=inputs)
    assert len(result["comparisons"]) == len(checks)
    for ref, actual in zip(checks, result["comparisons"]):
        for key, value in ref.items():
            assert abs(actual[key]-value) < 1e-8, (key, actual[key], value)
        print(actual["parameters"]["label"], actual["first"], actual["last"], json.dumps(ref))
    h = sdk/"win_hid8k.PEdcAGiM"/"mouse160.uba"
    polls = collections.defaultdict(list)
    for (addr, ep, pid), row in transactions(h):
        if ep and pid == 0x69:
            polls[(addr, ep)].append(row)
    addr, ep = max(polls, key=lambda k: sum(x[5] == 0xd2 for x in polls[k]))
    poll = polls[addr, ep]
    reports = [x for x in poll if x[5] == 0xd2 and len(x[4]) > 3]
    actual = call("hid_analyze", archive_id=load(h), session_id=session, address=addr, endpoint=ep, direction="IN")
    for key, rows in (("poll", poll), ("report", reports)):
        hz = (len(rows)-1)*rows[0][-1]/(rows[-1][1]-rows[0][1])
        print(key, hz, len(rows))
        assert len(rows) == actual[key+"s"] and abs(hz-actual[key+"_hz"]) < 1e-7
    print("session_id", session)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path, help="SDK output directory")
    parser.add_argument("--control", type=Path)
    args = parser.parse_args()
    check(Client(), args.output, args.control)
