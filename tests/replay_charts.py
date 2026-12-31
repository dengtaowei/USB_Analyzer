"""Reproduce the six chart scenarios on a disposable Linux Xvfb display."""
import argparse
import base64
import ctypes as ct
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from desktop.analyzer_mcp import Client
from desktop.scope_channel import exchange
from desktop.scope_mcp import Window
from test_charts import Rig, bulk_chart, custom, hid_chart, hid_wire, out_wire, raw_bulk, trace


def pixel(plot, x, y):
    left, top, width, height = plot["bounds"]
    lo, bottom, dx, dy = plot["viewport"]
    return [round(left+width*(x-lo)/dx), round(top+height*(1-(y-bottom)/dy))]


class Pointer:
    """Only send mouse input to the new nested display, never to the caller's."""
    def __init__(self, display):
        self.lib = ct.CDLL("libX11.so.6")
        self.test = ct.CDLL("libXtst.so.6")
        self.lib.XOpenDisplay.restype = ct.c_void_p
        self.d = ct.c_void_p(self.lib.XOpenDisplay(display.encode()))
        if not self.d:
            raise RuntimeError("Xvfb unavailable")
        tree = subprocess.check_output(["xwininfo", "-display", display, "-root", "-tree"]).decode()
        match = re.search(r'(0x[a-f0-9]+) "USB Scope[^\n]*\s+(\d+)x(\d+)\+(\d+)\+(\d+)', tree)
        if not match:
            raise RuntimeError(tree)
        self.window = ct.c_ulong(int(match[1], 16))
        self.offset = int(match[4]), int(match[5])

    def focus(self):
        window, mode = ct.c_ulong(), ct.c_int()
        self.lib.XGetInputFocus(self.d, ct.byref(window), ct.byref(mode))
        return window.value

    def resize(self, width, height):
        self.lib.XResizeWindow(self.d, self.window, width, height)
        self.lib.XFlush(self.d)
        time.sleep(.3)

    def move(self, point):
        x, y = [int(a+b) for a, b in zip(point, self.offset)]
        self.test.XTestFakeMotionEvent(self.d, -1, x, y, 0)
        self.lib.XFlush(self.d)
        time.sleep(.09)

    def click(self, start, end=None, button=1):
        self.move(start)
        self.test.XTestFakeButtonEvent(self.d, button, 1, 0)
        if end:
            self.move(end)
        self.test.XTestFakeButtonEvent(self.d, button, 0, 0)
        self.lib.XFlush(self.d)
        time.sleep(.22)


class Replay(Rig, unittest.TestCase):
    def start_ui(self):
        self.proc.terminate()
        self.proc.wait()
        self.launch()
        r, w = os.pipe()
        with os.fdopen(w, "wb"):
            server = subprocess.Popen(["Xvfb", "-displayfd", str(w), "-screen", "0", "1600x1000x24",
                                       "-nolisten", "tcp"], pass_fds=(w,))
        self.addCleanup(server.wait, timeout=8)
        self.addCleanup(server.terminate)
        with os.fdopen(r) as pipe:
            n = pipe.readline().strip()
        if not n.isdigit():
            raise RuntimeError("Cannot start private Xvfb")
        display = ":"+n
        os.environ.update(XDG_RUNTIME_DIR=str(self.home), XDG_CONFIG_HOME=str(self.home),
                          XDG_DATA_HOME=str(self.home), QT_QPA_PLATFORM="xcb", DISPLAY=display)
        gui = subprocess.Popen([os.environ["USB_SCOPE_GUI_EXE"], "--agent"])
        self.addCleanup(gui.wait, timeout=8)
        self.addCleanup(gui.terminate)
        self.window = Window(gui.pid)
        for _ in range(120):
            try:
                exchange(gui.pid, dict(op="status"))
                break
            except OSError:
                if gui.poll() is not None:
                    raise
                time.sleep(.05)
        self.mouse = Pointer(display)
        self.addCleanup(self.mouse.lib.XCloseDisplay, self.mouse.d)
        self.step("workspace", "on")
        self.step("aiFollow", "on")

    def step(self, op, value=""):
        self.window.call("scope_observe", {})
        reply = self.window.call("scope_step", dict(op=op, value=str(value)))
        state = json.loads(reply["content"][0]["text"])
        self.assertFalse(reply["isError"], (op, state.get("error")))
        self.assertTrue(state["checked"] and state["review"]["passed"])
        self.assertEqual(len(reply["content"]), 3)
        return state

    def snapshot(self, name):
        time.sleep(.18)
        reply = self.window.call("scope_observe", {})
        (self.out/(name+".png")).write_bytes(base64.b64decode(reply["content"][1]["data"]))
        s = json.loads(reply["content"][0]["text"])
        self.log[name] = {k: v for k, v in s.items() if k.startswith("ai") or k in
                          ("workspace", "seq", "busy", "mode", "policyDraft", "policyPage", "hardware")}
        self.log[name]["focus"] = self.mouse.focus()
        print(name, s.get("aiChartReading", ""), s["aiSeq"], flush=True)
        (self.out/"states.json").write_text(json.dumps(self.log, ensure_ascii=False, indent=2))
        return s

    def wait(self, **want):
        end = time.monotonic()+12
        while time.monotonic() < end:
            s = exchange(self.window.pid, dict(op="status"))
            if all(s.get(k) == v for k, v in want.items()):
                return s
            time.sleep(.08)
        self.fail(({k: s.get(k) for k in want}, want, s.get("aiError")))

    def show(self, *charts, layout="columns"):
        ids = [j["chart_id"] for j in charts]
        self.assertTrue(self.call("view_show_charts", session_id=self.sid, chart_ids=ids, layout=layout)["published"])
        time.sleep(.55)
        s = self.wait(aiCharts=True)
        self.assertEqual([p["chart_id"] for p in s["aiPlots"]], ids)
        return s["aiPlots"]

    def create(self, **spec):
        return self.call("chart_create", session_id=self.sid, **spec)

    def check_jump(self, ref, name):
        self.wait(aiPackets=True, aiLoading=False, aiError="", aiSeq=str(ref["seq"]),
                  aiLast=str(ref["last"]), aiArchive=ref["archive_id"])
        state = self.snapshot(name+"-packets")
        self.step("aiBack")
        back = self.snapshot(name+"-back")
        self.assertTrue(back["aiCharts"])
        for a, b in zip(state["aiPlots"], back["aiPlots"]):
            for k in ("viewport", "hidden", "selectedSeries", "selectedPoint"):
                self.assertEqual(a[k], b[k])

    def check_archives(self):
        """Replay optional clean raw bulk runs without copying the inputs into the report."""
        tasks, checks = [], []
        self.step("aiFollow", "off")
        for path, address, endpoint, first, last in self.archives:
            archive = self.run_task("archive_open", path=str(Path(path).resolve()))
            a, ep, lo, hi = map(int, (address, endpoint, first, last))
            task = self.call("throughput_analyze", archive_id=archive["archive_id"], address=a, endpoint=ep,
                             direction="OUT", first=lo, last=hi, series="periods", align="first_success",
                             period_us=10000, limit=256)["task_id"]
            tasks.append(task)
            result = self.call("task_wait", task_id=task)["result"]
            raw, _ = raw_bulk(Path(archive["local_path"]), a, ep, lo, hi)
            self.assertFalse(result["series"]["more"], "Select up to 256 observed 10 ms buckets")
            self.assertEqual(result["series"]["total"], len(raw))
            rows = []
            for row in result["series"]["rows"]:
                index = int(row["elapsed_ms"]/10)
                for k in ("first", "last", "payload_bytes", "out_nak", "mib_s", "start_tick"):
                    self.assertEqual(row[k], raw[index][k], (path, index, k))
                rows.append(dict(index=index, wire=raw[index], engine=row))
            checks.append(dict(name=Path(path).name, sha=archive.get("sha256"), address=a, endpoint=ep,
                               first=lo, last=hi, archive_id=archive["archive_id"], checks=rows))
            print(Path(path).name, len(rows), "buckets matched", flush=True)
        (self.out/"real.json").write_text(json.dumps(checks, ensure_ascii=False, indent=2))
        charts = [self.create(**bulk_chart(tasks, field)) for field in ("mib_s", "out_nak")]
        self.call("view_show_charts", session_id=self.sid, chart_ids=[c["chart_id"] for c in charts], layout="columns")
        time.sleep(.5)
        self.step("aiFollow", "on")
        plot = self.snapshot("real-comparison")["aiPlots"][0]
        for i in (0, 1):
            points = charts[0]["series"][i]["points"]
            p = points[min(3, len(points)-1)]
            self.mouse.click(plot["legend"][1-i])
            target = pixel(plot, p["x"], p["y"])
            self.mouse.move(target)
            self.snapshot(f"real-{i}-hover")
            self.mouse.click(target)
            self.check_jump(p["refs"][0], f"real-{i}")
            self.mouse.click(plot["legend"][1-i])

    def runTest(self):
        self.log = {}
        self.sid = self.call("session_create", goal="USB 工作台图表复核")["session_id"]
        first = self.create(**custom())
        self.call("view_show_charts", session_id=self.sid)
        self.start_ui()
        self.wait(aiCharts=True)
        self.snapshot("01-line")
        key = first["chart_id"]
        self.assertEqual(first, self.call("chart_get", chart_id=key))
        changed = self.call("chart_update", chart_id=key, version=1, type="bar", title="分组统计")
        self.show(changed)
        self.snapshot("01-bar")
        self.step("aiFollow", "off")

        ids, tasks, samples = [], [], []
        for i in (0, 1):
            path = self.out/f"sample-{i}.uba"
            aid = self.run_task("archive_open", path=trace(path, out_wire(i)))["archive_id"]
            ids.append(aid)
            t = self.call("throughput_analyze", archive_id=aid, address=3, endpoint=1, direction="OUT",
                          series="periods", period_us=10000, align="first_success")["task_id"]
            tasks.append(t)
            engine = self.call("task_wait", task_id=t)["result"]["series"]["rows"]
            rows, retries = raw_bulk(path)
            for k, row in enumerate(engine):
                for field in ("first", "last", "start_tick", "payload_bytes", "out_nak", "mib_s"):
                    self.assertEqual(row[field], rows[k][field])
            samples.append(dict(archive=aid, raw=rows, engine=engine, retries=retries))
        rate, nak = (self.create(**bulk_chart(tasks, y)) for y in ("mib_s", "out_nak"))
        hid = hid_wire()
        h = self.run_task("archive_open", path=trace(self.out/"hid.uba", hid))["archive_id"]
        task = self.call("hid_analyze", archive_id=h, direction="IN", endpoint=1)["task_id"]
        self.call("task_wait", task_id=task)
        hist = self.create(**hid_chart(task))
        reports = [p for p in hid.rows if p.raw[0] == 0x69]
        raw = [dict(archive_id=h, seq=a.seq, last=b.seq) for a, b in zip(reports, reports[1:])
               if 3000 <= (b.ticks-a.ticks)/60 < 3500]
        target = hist["series"][0]["points"][1]
        self.assertEqual((target["y"], target["refs"]), (len(raw), raw))
        retries = samples[0]["retries"]
        points = [dict(archive_id=ids[0], x=i, y=r["wait_us"], seq=r["seq"], last=r["last"])
                  for i, r in enumerate(retries)]
        points.append(dict(x=len(points), y=120, label="无证据样本"))
        scatter = self.create(title="OUT 重试等待", type="scatter", hypothesis="等待可能与主机调度有关",
                              x_axis=dict(kind="number", label="重试序号"), y_axis=dict(label="等待", unit="µs"),
                              series=[dict(source="ai", method="同载荷重试 OUT 与前次 NAK 的 tick 差 ÷ 60",
                                           name="等待时间", points=points)])
        (self.out/"checks.json").write_text(json.dumps(dict(samples=samples, hid=raw, scatter=scatter),
                                                       ensure_ascii=False, indent=2))
        self.call("view_show_charts", session_id=self.sid, chart_ids=[rate["chart_id"], nak["chart_id"]], layout="columns")
        time.sleep(.5)
        self.step("aiFollow", "on")
        s = self.snapshot("02-columns")
        self.assertEqual(s["aiColumns"], 2)
        plot = s["aiPlots"][0]
        self.mouse.click(plot["legend"][1])
        self.wait(aiCharts=True)
        left, top, width, height = plot["bounds"]
        self.mouse.click([left+5, top+6], [left+width*.82, top+height-9])
        zoom = self.snapshot("02-zoom")["aiPlots"][0]
        self.assertEqual(zoom["hidden"], [1])
        self.assertLess(zoom["viewport"][2], plot["viewport"][2])
        self.mouse.click([left+100, top+50], [left+115, top+58], button=3)
        pan = self.snapshot("02-pan")["aiPlots"][0]
        self.assertNotEqual(pan["viewport"], zoom["viewport"])
        for i in (0, 1):
            point = rate["series"][i]["points"][1]
            p = pixel(pan, point["x"], point["y"])
            self.mouse.move(p)
            self.assertIn(("样本 A", "样本 B")[i], self.snapshot(f"02-hover-{i}")["aiChartReading"])
            self.mouse.click(p)
            self.check_jump(point["refs"][0], f"02-{i}")
            if not i:
                self.mouse.click(plot["reset"])
                self.mouse.click(plot["legend"][1])
                pan = self.snapshot("02-reset")["aiPlots"][0]
                self.assertEqual(pan["viewport"], plot["viewport"])
        self.mouse.resize(1150, 710)
        self.assertEqual(self.snapshot("02-narrow")["aiColumns"], 1)
        self.mouse.resize(1470, 885)
        self.show(nak, rate, layout="stack")
        self.assertEqual(self.snapshot("02-stack")["aiColumns"], 1)
        plot = self.show(hist)[0]
        self.snapshot("03-hist")
        self.mouse.click(pixel(plot, 3250, 1.5))
        s = self.snapshot("03-matches")
        self.assertEqual(s["aiMatches"], len(raw))
        for i, ref in enumerate(raw):
            self.mouse.click(s["aiMatchPositions"][i])
            self.check_jump(ref, f"03-{i}")

        plot = self.show(scatter)[0]
        self.snapshot("04-scatter")
        i = max(range(len(retries)), key=lambda k: points[k]["y"])
        self.mouse.click(pixel(plot, i, points[i]["y"]))
        self.check_jump(points[i], "04-retry")
        self.mouse.click(pixel(plot, points[-1]["x"], points[-1]["y"]))
        self.assertIn("无关联报文", self.snapshot("04-unlinked")["aiChartReading"])

        self.step("aiFollow", "off")
        self.step("aiCharts", "off")
        self.step("workspace", "off")
        self.step("open", self.out/"sample-0.uba")
        self.step("row", "2")
        self.step("mode", "filter")
        self.step("policy", "trigger")
        self.step("triggerSource", "setup")
        before = self.snapshot("05-before")
        self.assertTrue(before["seq"] and before["policyDraft"])
        other = Client(client_id="second")
        revised = other.call("chart_update", dict(chart_id=key, version=2, title="后台更新 · 人工浏览"))
        self.assertEqual(revised["version"], 3)
        self.assertTrue(other.call("view_show_charts", dict(session_id=self.sid, chart_ids=[key]))["published"])
        time.sleep(.65)
        self.snapshot("05-after")
        self.assertEqual(self.log["05-before"], self.log["05-after"])
        self.assertTrue((self.out/"05-before.png").read_bytes() == (self.out/"05-after.png").read_bytes())
        self.step("policy", "cancel")
        self.step("workspace", "on")
        self.step("aiSession", self.sid)
        self.step("aiCharts", "on")
        s = self.snapshot("05-reopened")
        self.assertEqual(s["aiPlots"][0]["version"], 3)
        self.step("aiFollow", "on")
        plot = self.show(scatter)[0]
        src = self.out/"sample-0.uba"
        moved = src.rename(self.out/"hidden.uba")
        try:
            self.assertIn("归档", self.client.call("view_show_charts",
                          dict(session_id=self.sid, chart_ids=[scatter["chart_id"]]))["error"])
            self.mouse.click(pixel(plot, i, points[i]["y"]))
            self.assertIn("归档", self.snapshot("06-missing")["aiError"])
            self.step("aiBack")
        finally:
            moved.rename(src)
        self.mouse.click(pixel(plot, i, points[i]["y"]))
        self.check_jump(points[i], "06-restored")
        if self.archives:
            self.check_archives()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path, help="New evidence directory")
    parser.add_argument("--bulk", action="append", nargs=5, metavar=("PATH", "ADDRESS", "EP", "FIRST", "LAST"),
                        help="Optional real clean OUT run. Specify twice.")
    args = parser.parse_args()
    if args.bulk and len(args.bulk) != 2:
        parser.error("Specify two --bulk runs")
    run = Replay()
    run.archives = args.bulk
    run.out = args.output.resolve()
    run.out.mkdir(parents=True)
    result = unittest.TextTestRunner(verbosity=2).run(run)
    sys.exit(not result.wasSuccessful())
