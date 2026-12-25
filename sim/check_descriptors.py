"""Compare the paired usbfs string-0 reads to a replay timeline, in order."""
import argparse
import csv
from pathlib import Path


def require(ok, label):
    if not ok:
        raise ValueError(label)


def compare(directory):
    expected = []
    for line in (directory / "host.txt").read_text().splitlines():
        if line.startswith("elapsed_ms"):
            continue
        _, length, size, data = line.split()
        require(len(bytes.fromhex(data)) == int(size), "host length mismatch")
        expected.append((int(length), data))
    with (directory / "timeline.csv").open(encoding="utf-8-sig", newline="") as f:
        packets = list(csv.DictReader(f))
    starts = [i for i, p in enumerate(packets) if p["pid"] == "SETUP"]
    require(len(starts) == len(expected) > 0, "unexpected SETUP count")
    result = []
    for idx, (start, end) in enumerate(zip(starts, starts[1:] + [len(packets)])):
        group = packets[start:end]
        token, req, ack = group[:3]
        label = "request %d" % (idx + 1)
        length, reply = expected[idx]
        addr = token["addr"]
        require(token["ep"] == "0" and token["check"] == "OK", label)
        setup = "800600030000" + length.to_bytes(2, "little").hex()
        require(req["raw_hex"][2:-4] == setup and req["pid"] == "DATA0"
                and req["check"] == "OK" and ack["pid"] == "ACK", label)
        def data(direction, body):
            return [i for i, p in enumerate(group[1:-1], 1)
                    if p["pid"] == "DATA1" and p["check"] == "OK"
                    and p["token"] == direction and p["ep"] == "0" and p["addr"] == addr
                    and p["raw_hex"][2:-4] == body and group[i+1]["pid"] == "ACK"
                    and group[i-1]["pid"] == direction and group[i-1]["check"] == "OK"]
        responses, statuses = data("IN", reply), data("OUT", "")
        require(len(responses) == len(statuses) == 1 and responses[0] < statuses[0], label)
        result.append((idx+1, length, token["seq"], group[responses[0]]["seq"],
                       group[statuses[0]+1]["seq"], reply))
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("report", type=Path)
    args = parser.parse_args()
    rows = compare(args.report)
    with (args.report / "matched.csv").open("x", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["request", "wLength", "setup_seq", "response_seq", "status_ack_seq", "data"])
        writer.writerows(rows)
    print("matched %d host requests including data and status ACKs" % len(rows))
