"""Headless Analyzer MCP regression and deterministic wire fixtures for replay."""
from concurrent.futures import ThreadPoolExecutor
import json
import subprocess
import sys
import unittest

from desktop.analyzer_mcp import Client
from usbana.io.blocks import read
from usbana.model import Notice, Packet
if __package__:
    from .test_analyzer import ENGINE, ROOT, Rig, Wire, trace
else:
    from test_analyzer import ENGINE, ROOT, Rig, Wire, trace


def custom():
    return dict(title="队列深度与可用额度", type="line",
                x_axis=dict(kind="category", label="检查点", labels=["起点", "加载", "中间", "结束"]),
                y_axis=dict(label="计数", unit="次"),
                series=[dict(name=n, source="ai", method="测试向量", points=[dict(x=i, y=y) for i, y in enumerate(ys)])
                        for n, ys in [("空闲额度", [2, 0, None, 5]), ("待发队列", [1, 3, 4, 2])]],
                annotations=[dict(type="threshold", label="上限 4", y=4),
                             dict(type="region", label="观察区", x=1.15, x2=1.8),
                             dict(type="point", label="峰值", x=2, y=4)])


def out_wire(second=False):
    w = Wire()
    w.sof(5 if second else 1)
    w.service(b'X', endpoint=1)
    w.put(b'\x5a')  # NAK before the alignment origin
    base = w.t
    toggle = 0
    for i, count in enumerate([4, 2, 6, 5, 2] if second else [3, 5, 2, 4, 6]):
        w.t = base + i*600000
        for k in range(count):
            pid = [0xc3, 0x4b][toggle]
            payload = bytes([i, k]) * 256
            if k and (k+i+second) % 2:
                w.service(payload, pid, 1)
                w.t += len(payload)
                w.put(b'\x5a')
                w.t += 18000 if i == 1 else 900
            w.service(payload, pid, 1)
            w.t += len(payload)
            w.put(b'\x96' if k == 1 else b'\xd2')
            if k == 1:
                w.service(payload, pid, 1)
                w.t += len(payload)
                w.put(b'\xd2')  # duplicate acknowledged DATA PID
            toggle ^= 1
    return w


def raw_bulk(path, address=3, endpoint=1, first=1, last=2**53-1):
    """Independent check on clean USB2 OUT/DATA/handshake triplets, no engine calls."""
    buckets, retries = {}, []
    prev_pid = origin = rejected = None

    def bucket(token, handshake):
        index = (token.ticks-origin)*100//src.hz
        row = buckets.setdefault(index, dict(first=token.seq, start_tick=origin+index*src.hz//100,
                                             payload_bytes=0, out_nak=0, duplicates=0, ping_nak=0))
        row["last"] = handshake.seq
        return row

    a = b = None
    with path.open("rb") as f:
        src = read(f)
        for c in src.records:
            a, b, tail = b, c, a
            if c.seq > last:
                break
            if not all(isinstance(r, Packet) and r.raw and not r.rx_error for r in (tail, a, b)):
                continue
            if (origin is not None and a.raw[0] == 0xb4 and b.raw[0] in (0xd2, 0x5a)
                    and int.from_bytes(a.raw[1:], "little") & 2047 == address + endpoint*128):
                bucket(a, b)["ping_nak"] += int(b.raw[0] == 0x5a)
            if tail.raw[0] != 0xe1 or int.from_bytes(tail.raw[1:], "little") & 2047 != address + endpoint*128:
                continue
            if a.raw[0] not in (0xc3, 0x4b) or b.raw[0] not in (0xd2, 0x96, 0x5a):
                continue
            nak = b.raw[0] == 0x5a
            duplicate = not nak and a.raw[0] == prev_pid
            if not nak:
                prev_pid = a.raw[0]
            if tail.seq < first:
                continue
            if rejected and rejected[0] == a.raw:
                r = rejected[1]
                retries.append(dict(seq=r.seq, last=tail.seq, wait_us=(tail.ticks-r.ticks)*1e6/src.hz))
            rejected = (a.raw, b) if nak else None
            if origin is None:
                if nak or duplicate:
                    continue
                origin = tail.ticks
            row = bucket(tail, b)
            row["out_nak"] += int(nak)
            row["duplicates"] += int(duplicate)
            if not nak and not duplicate:
                row["payload_bytes"] += len(a.raw)-3
    for row in buckets.values():
        row["mib_s"] = row["payload_bytes"]*100/1048576
    return buckets, retries


def hid_wire():
    w = Wire()
    for i, frames in enumerate((1, 1, 3, 1, 1, 3, 1, 3, 1)):
        w.sof(frames*8)
        w.service(bytes([i, 0]), pid=(0xc3, 0x4b)[i % 2])
        w.put(b'\xd2')
    return w


def bulk_chart(tasks, field="mib_s"):
    rate = field == "mib_s"
    return dict(title="有效吞吐率" if rate else "OUT NAK 次数", type="line" if rate else "bar",
                x_axis=dict(kind="time", label="相对时间", unit="ms", alignment="first_success"),
                y_axis=dict(label="有效吞吐" if rate else "OUT NAK", unit="MiB/s" if rate else "次"),
                experiment="A / B  ·  10 ms 桶",
                series=[dict(name=name, source="engine", task_id=task, result="series", x_field="elapsed_ms",
                             y_field=field) for name, task in zip(("样本 A", "样本 B"), tasks)])


def hid_chart(task):
    return dict(title="HID 报告间隔分布", type="histogram", bin_width=500,
                x_axis=dict(kind="number", label="报告间隔", unit="µs"), y_axis=dict(label="频数", unit="次"),
                series=[dict(name="中断 IN", source="engine", task_id=task, x_field="us")])


@unittest.skipUnless(ENGINE, "Set USB_SCOPE_ENGINE to the native executable")
class ChartTests(Rig, unittest.TestCase):
    def setUp(self):
        super().setUp()
        self.sid = self.call("session_create", goal="图表验证")["session_id"]

    def create(self, **kwargs):
        return self.call("chart_create", session_id=self.sid, **kwargs)

    def task(self, op, **params):
        key = self.call(op, session_id=self.sid, **params)["task_id"]
        self.assertEqual(self.call("task_wait", task_id=key)["status"], "done")
        return key

    def test_stdio_restart_conflict(self):
        args = dict(session_id=self.sid, **custom())
        request = dict(jsonrpc="2.0", id=1, method="tools/call", params=dict(name="chart_create", arguments=args))
        p = subprocess.run([sys.executable, ROOT/"desktop/analyzer_mcp.py"], check=True,
                           input=json.dumps(request).encode()+b"\n", stdout=subprocess.PIPE, timeout=10)
        saved = json.loads(p.stdout)["result"]["structuredContent"]
        self.assertEqual(saved["spec"], custom())
        key = saved["chart_id"]
        self.assertIsNone(self.call("view_show_charts", session_id=self.sid)["displayed"])
        self.proc.terminate()
        self.proc.wait()
        self.launch()
        self.assertEqual(self.call("chart_get", chart_id=key), saved)
        self.assertEqual([p["y"] for p in saved["series"][0]["points"]], [2, 0, None, 5])
        with ThreadPoolExecutor(2) as pool:
            def update(i):
                return Client().call("chart_update", dict(chart_id=key, version=1, type="bar", title=str(i)))
            results = list(pool.map(update, (1, 2)))
        self.assertEqual(sum("error" in r for r in results), 1)
        self.assertIn("版本冲突", next(r["error"] for r in results if "error" in r))
        self.assertEqual(self.call("chart_list", session_id=self.sid)["rows"][0]["version"], 2)
        bad = custom()
        bad["series"][0]["script"] = "no"
        with self.assertRaisesRegex(ValueError, "unknown"):
            self.create(**bad)

    def test_raw_periods(self):
        tasks, archives = [], []
        for i in (0, 1):
            path = self.home/f"{i}.uba"
            aid = self.run_task("archive_open", path=trace(path, out_wire(i)))["archive_id"]
            archives.append(aid)
            task = self.task("throughput_analyze", archive_id=aid, address=3, endpoint=1, direction="OUT",
                             series="periods", period_us=10000, align="first_success")
            tasks.append(task)
            rows = self.call("task_result", task_id=task)["result"]["series"]["rows"]
            raw, _ = raw_bulk(path)
            self.assertEqual(len(rows), 5)
            for j, row in enumerate(rows):
                self.assertEqual(row["elapsed_ms"], j*10)
                for key in ("first", "last", "payload_bytes", "out_nak", "mib_s", "start_tick"):
                    self.assertEqual(row[key], raw[j][key])
        spec = bulk_chart(tasks)
        spec["series"][0]["start_tick"] = 600000
        chart = self.create(**spec)
        self.assertEqual(chart["series"][0]["points"][0]["x"], 10)
        for a, s in zip(archives, chart["series"]):
            self.assertTrue(all(p["refs"][0]["archive_id"] == a for p in s["points"]))
        del spec["x_axis"]["alignment"]
        self.assertIn("alignment", self.client.call("chart_create", dict(session_id=self.sid, **spec))["error"])
        spec["series"][0]["y_field"] = "not_a_metric"
        self.assertIn("字段", self.client.call("chart_update", dict(chart_id=chart["chart_id"], version=1, **spec))["error"])
        self.assertEqual(self.call("chart_get", chart_id=chart["chart_id"]), chart)

    def test_histogram_and_gap(self):
        w = hid_wire()
        for case in ("clean", "gap"):
            if case == "gap":
                w.rows.insert(22, Notice(23, w.rows[21].ticks+1, "gap", "fifo lost 1 packets"))
                w.rows = [row._replace(seq=i+1) for i, row in enumerate(w.rows)]
            aid = self.run_task("archive_open", path=trace(self.home/f"{case}.uba", w))["archive_id"]
            task = self.task("hid_analyze", archive_id=aid, direction="IN", endpoint=1)
            spec = hid_chart(task)
            plot = self.create(**spec)
            bins = plot["series"][0]["points"]
            if case == "clean":
                self.assertEqual([p["y"] for p in bins], [5, 3])
                self.assertEqual(len(bins[1]["refs"]), 3)
            else:
                self.assertTrue(plot["warnings"])
                self.assertEqual(sum(p["y"] for p in bins), 7)
                spec.update(type="line")
                spec["series"][0].update(x_field="first", y_field="us")
                points = self.create(**spec)["series"][0]["points"]
                self.assertTrue(any(p.get("break_before") for p in points))

    def test_rows_and_paging(self):
        task = self.task("transaction_query", archive_id=self.archive, limit=2, **{"async": True})
        spec = dict(title="事务包长", type="scatter", x_axis=dict(kind="number", label="包号"),
                    y_axis=dict(label="大小", unit="B"),
                    series=[dict(name="字节", source="engine", task_id=task, result="rows",
                                 x_field="first", y_field="bytes")])
        chart = self.create(**spec)
        self.assertEqual(chart["series"][0]["points"][0],
                         dict(x=2, y=4, refs=[dict(archive_id=self.archive, seq=2, last=4)]))
        self.assertTrue(any("分页" in s for s in chart["warnings"]))
        spec["series"][0]["points"] = [dict(x=2, y=9)]
        self.assertIn("error", self.client.call("chart_create", dict(session_id=self.sid, **spec)))

    def gap_archive(self):
        w = Wire()
        for i in (0, 1, 3, 4, 5):
            w.t = 600000*i+100
            w.service(b'xy', 0xc3 if i in (0, 3, 5) else 0x4b, 1)
            w.put(b'\xd2')
            if i == 4:
                w.rows.append(Notice(len(w.rows)+1, w.t, "gap", "fifo lost 1 packets"))
        return self.run_task("archive_open", path=trace(self.home/"gap.uba", w))["archive_id"]

    def test_blank_period_and_gap(self):
        aid = self.gap_archive()
        task = self.task("throughput_analyze", archive_id=aid, address=3, endpoint=1, direction="OUT",
                         series="periods", period_us=10000, align="first_success")
        rows = self.create(**bulk_chart([task]))["series"][0]["points"]
        self.assertEqual([p["x"] for p in rows], [0, 10, 30, 40, 50])
        self.assertTrue(rows[2]["break_before"])
        self.assertIsNone(rows[3]["y"])
        self.assertGreater(rows[4]["y"], 0)

    def test_projection_does_not_change_evidence_or_validity(self):
        aid = self.gap_archive()
        params = dict(archive_id=aid, address=3, endpoint=1, direction="OUT",
                      series="periods", period_us=10000, align="first_success")
        full = self.task("throughput_analyze", **params)
        narrow = self.task("throughput_analyze", fields=["success_packets"], **params)
        reply = self.call("task_result", task_id=narrow)["result"]
        self.assertTrue(all(set(r) == {"success_packets"} for r in reply["series"]["rows"]))
        self.assertNotIn("_sample", json.dumps(reply))
        expected = self.create(**bulk_chart([full]))
        self.proc.terminate()
        self.proc.wait()
        self.launch()
        actual = self.create(**bulk_chart([narrow]))
        points = actual["series"][0]["points"]
        self.assertEqual(points, expected["series"][0]["points"])
        self.assertEqual(actual["warnings"], expected["warnings"])
        self.assertEqual(points[0]["refs"], [dict(archive_id=aid, seq=1, last=3)])
        self.assertTrue(points[2]["break_before"])
        self.assertIsNone(points[3]["y"])
        self.assertIn("error", self.client.call("chart_create", dict(session_id=self.sid,
                           **bulk_chart([narrow], "unknown_field"))))

    def test_comparison_inputs_keep_separate_projections(self):
        sources = []
        for i, field in enumerate(["out_nak", "elapsed_ms"]):
            aid = self.run_task("archive_open", path=trace(self.home/f"compare{i}.uba", out_wire(i)))["archive_id"]
            sources.append(dict(archive_id=aid, address=3, endpoint=1, direction="OUT", series="periods",
                                align="first_success", period_us=10000, fields=[field]))
        task = self.task("capture_compare", inputs=sources)
        data = self.call("task_result", task_id=task)["result"]["comparisons"]
        spec = bulk_chart([task, task])
        for i, s in enumerate(spec["series"]):
            s["input_index"] = i
            for row in data[i]["series"]["rows"]:
                self.assertEqual(list(row), sources[i]["fields"])
        chart = self.create(**spec)
        for i, series in enumerate(chart["series"]):
            self.assertEqual(series["points"][0]["refs"][0]["archive_id"], sources[i]["archive_id"])
        self.assertNotEqual(chart["series"][0]["points"][0]["y"], chart["series"][1]["points"][0]["y"])
        self.assertNotIn("_sample", json.dumps(self.call("task_status", task_id=task)))

    def test_query_fields_are_output_only(self):
        query = dict(archive_id=self.archive, fields=["reply"], limit=1)
        expected = [{"reply": "NAK"}]
        self.assertEqual(self.call("transaction_query", **query)["rows"], expected)
        task = self.task("transaction_query", **query, **{"async": True})
        self.assertEqual(self.call("task_result", task_id=task)["result"]["rows"], expected)
        result = self.create(title="完整事务", type="scatter", x_axis=dict(kind="number", label="tick"),
                             y_axis=dict(label="字节"), series=[dict(source="engine", name="管道", task_id=task,
                             result="rows", x_field="tick", y_field="bytes", first=2, last=2)])
        p = result["series"][0]["points"][0]
        self.assertEqual((p["x"], p["y"]), (7520, 4))
        self.assertEqual(p["refs"], [dict(archive_id=self.archive, seq=2, last=4)])
        self.assertEqual(self.call("task_list", fields=["task_id"], limit=1)["rows"], [{"task_id": task}])

    def test_invalid_and_missing(self):
        ev = self.call("session_add_evidence", archive_id=self.archive, session_id=self.sid,
                       seq=4, last=9, conclusion="retry")["evidence_id"]
        spec = custom()
        spec["series"][0]["points"][0]["evidence_id"] = ev
        chart = self.create(**spec)
        self.assertEqual(chart["series"][0]["source"], "ai")
        self.assertEqual(chart["series"][0]["points"][0]["refs"], [dict(archive_id=self.archive, seq=4, last=9)])
        for point in [dict(archive_id=self.archive, seq=9999), dict(evidence_id=ev, seq=1),
                      dict(evidence_id="unknown"), dict(archive_id="unknown", seq=1)]:
            spec["series"][0]["points"][0] = dict(x=0, y=2, **point)
            self.assertIn("error", self.client.call("chart_update", dict(chart_id=chart["chart_id"], version=1, **spec)))
        self.assertEqual(self.call("chart_get", chart_id=chart["chart_id"]), chart)
        src = self.home/"测试 文件.uba"
        dst = src.rename(self.home/"hidden")
        self.assertIn("归档", self.client.call("view_show_charts", dict(session_id=self.sid))["error"])
        self.assertIn("归档", self.call("chart_get", chart_id=chart["chart_id"])["warnings"][-1])
        dst.rename(src)
        self.assertTrue(self.call("view_show_charts", session_id=self.sid)["published"])

    def test_unknown_chart_version_is_not_overwritten(self):
        chart = self.create(**custom())
        path = self.home/"charts"/(self.sid+".json")
        original = path.read_bytes()
        self.assertEqual(json.loads(original)["schema_version"], 1)
        future = json.dumps(dict(json.loads(original), schema_version=200)).encode()
        path.write_bytes(future)
        try:
            result = self.client.call("chart_update", dict(chart_id=chart["chart_id"], version=1, title="ignored"))
            self.assertIn("版本", result["error"])
            self.assertEqual(path.read_bytes(), future)
        finally:
            path.write_bytes(original)
        self.assertEqual(self.call("chart_get", chart_id=chart["chart_id"]), chart)
