"""USB Analyzer stdio MCP. Local engine transport only, no Qt or display imports."""
import argparse
import base64
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import uuid

STR = {"type": "string", "minLength": 1}
BOOL = {"type": "boolean"}
OBJ = {"type": "object"}
NUM = {"type": "number"}


def integer(lo=0, hi=9007199254740991):
    return {"type": "integer", "minimum": lo, "maximum": hi}


def choice(values):
    return {"type": "string", "enum": values.split()}


def array(item, maximum=64, minimum=1):
    return {"type": "array", "items": item, "minItems": minimum, "maxItems": maximum}


def schema(props, required=""):
    return dict(type="object", properties=props, additionalProperties=False, required=required.split())


PAGE = dict(offset=integer(0, 2147483647), limit=integer(1, 256), fields=array(STR))
WINDOW = dict(first=integer(1), last=integer(1), start_tick=integer(), end_tick=integer())
PIPE = dict(address=integer(0, 127), endpoint=integer(0, 15), direction=choice("IN OUT"))
CONFIG = dict(mode=choice("RAW FILTER"), speed=choice("FS HS"), duration_ms=integer(100, 43200000),
              policy=dict(type="object", description="USB Scope FILTER policy JSON. See policy_presets."))
SESSION = dict(session_id=STR)
ARCH = dict(archive_id=STR)
TASK = dict(task_id=STR)
ASYNC = {"async": BOOL, **SESSION}
STREAMS = dict(streams=array(OBJ, 32))
PACKETS = dict(**ARCH, **WINDOW, **PIPE, filter={"type": "string"}, text=STR)
EVENTS = choice("IN OUT PING SETUP DATA HANDSHAKE OUT_ACK OUT_NAK OUT_NYET PING_ACK PING_NAK IN_ACK IN_NAK SUCCESS REPORT")
METRICS = {**ARCH, **WINDOW, **PIPE, **PAGE, "from": EVENTS, "to": EVENTS,
           "series": choice("bursts periods frames retries timing success reports polls requests"),
           "align": choice("first_transaction first_success"), "period_us": integer(1, 86400000000), "burst_gap_us": integer(1, 86400000000),
           "request_bytes": integer(1), "expected_hz": {"type": "integer", "enum": [1000, 2000, 4000, 8000]}, "label": STR}
NOTES = dict(goal=STR, device=STR, firmware=STR, hardware=STR, host=STR, conditions=STR,
             step=STR, steps=array(STR), progress=integer(0, 100), status=STR, report=STR)
TOOLS = {}


def register(names, description, props=None, required=""):
    for name in names.split():
        TOOLS[name] = dict(name=name, description=description, inputSchema=schema(props or {}, required))


register("engine_status", "Engine process ID, active task and manual lock.")
register("device_list device_status device_disconnect", "Discover instruments and inspect lease. Disconnect drops only this client's selection.")
register("device_connect", "Probe USB and select an instrument. Omit device_id only for one device.", dict(device_id=STR))
register("capture_configure capture_validate", "Merge or validate next capture settings for this client. Defaults RAW HS 1000 ms.", CONFIG)
register("policy_get policy_presets", "Read next settings or built-in FILTER presets.")
register("policy_set policy_validate", "Set or validate next FILTER policy, including triggers.", CONFIG, "policy")
register("policy_preview", "Start async RAW archive policy estimate.", {**ARCH, **CONFIG, **SESSION}, "archive_id policy")
register("capture_start", "Start an async capture with frozen settings. Optional new absolute .uba path.",
         dict(**SESSION, **STREAMS, path=STR))
register("capture_stop task_cancel", "Request graceful stop or cancellation. Owner only. Check final task status.", TASK, "task_id")
register("capture_status task_status capture_result task_result", "Get progress or final task with result and original parameters.", TASK, "task_id")
register("capture_wait task_wait", "Wait up to timeout_ms (default 30000). Returns running on timeout, final result otherwise.",
         dict(**TASK, timeout_ms=integer(0, 43260000)), "task_id")
register("task_list capture_list archive_list", "Newest first, optional session_id. Returns total, rows, more.", {**PAGE, **SESSION})
register("archive_open", "Index an absolute UBA or UBA.zst asynchronously. Optional ISO profile.",
         dict(**SESSION, **STREAMS, path=STR), "path")
register("archive_info", "Archive provenance, counters, tick_hz and data quality.", ARCH, "archive_id")
register("archive_export", "Async export to new absolute .pcapng (packet filters) or .wav (1-based stream, frames 'start:end' exclusive end).",
         dict(**PACKETS, **SESSION, path=STR, stream=integer(1), frames=STR, fill_silence=BOOL, gain_db=NUM), "archive_id path")
register("packet_query packet_search", "Packet rows in inclusive range. USB Scope display filter and/or text in summary or spaced hex.",
         {**PACKETS, **PAGE, **ASYNC}, "archive_id")
register("packet_get", "One original packet including raw hex.", dict(**ARCH, seq=integer(1), fields=array(STR)), "archive_id seq")
register("packet_context", "Context by sequence number, default ±5.", dict(**ARCH, seq=integer(1), radius=integer(0, 127), fields=array(STR)), "archive_id seq")
register("transaction_query", "Transactions with token, DATA PID, response and linked packets.",
         {**ARCH, **WINDOW, **PIPE, **PAGE, **ASYNC}, "archive_id")
register("control_transfer", "List control transfers by SETUP pattern (8 hex bytes, ?? wildcard), or detail by SETUP token/DATA seq.",
         dict(**ARCH, **WINDOW, **PAGE, **ASYNC, seq=integer(1), pattern=STR, address=integer(0, 127)), "archive_id")
register("anomaly_query", "Paged protocol abnormality events.", dict(**ARCH, **PAGE, **ASYNC, first=integer(1), last=integer(1)), "archive_id")
register("protocol_query", "Protocol expression or all events. Returns paged observations.",
         dict(**ARCH, **PAGE, **ASYNC, query={"type": "string"}, first=integer(1), last=integer(1)), "archive_id")
register("descriptor_decode endpoint_statistics", "Paged descriptor trees or endpoint observations.", {**ARCH, **PAGE, **ASYNC}, "archive_id")
register("iso_analyze audio_analyze", "ISO/audio summaries or events/points of a 1-based stream.",
         dict(**ARCH, **PAGE, **ASYNC, stream=integer(1), series=choice("events points")), "archive_id")
for op, series in zip("throughput retry sof timing hid request".split(), "bursts retries frames timing reports requests".split()):
    register(op + "_analyze", f"Async performance metrics, default series {series}. Inclusive ranges, tick_hz clock, MiB/s, microseconds. Request boundaries inferred.",
             {**METRICS, **SESSION}, "archive_id" + (" request_bytes address endpoint direction" if op == "request" else ""))
register("capture_compare", "Async comparison with independent parameters and labels for each input.",
         dict(**SESSION, inputs=array(schema(METRICS, "archive_id"), 12, 2)), "inputs")
register("session_create", "Create a durable investigation.", NOTES, "goal")
register("session_update", "Update session notes and progress.", {**NOTES, **SESSION}, "session_id")
register("session_list", "Newest investigations first.", PAGE)
register("session_result", "Read investigation, evidence, tasks and archives.", {**SESSION, **PAGE}, "session_id")
register("session_add_evidence", "Attach AI interpretation to an original packet. Inclusive tick bounds must contain both seq and last.",
         dict(**SESSION, **ARCH, **TASK, seq=integer(1), last=integer(1), start_tick=integer(), end_tick=integer(),
              problem=STR, conclusion=STR, conditions=STR, expected=STR, actual=STR, basis=STR, comparison=STR,
              hypothesis=STR), "session_id archive_id seq conclusion")
register("view_open", "Publish session focus to an existing following workspace. Never opens or activates windows.", SESSION)
register("view_show_capture", "Publish archive focus.", ARCH, "archive_id")
register("view_locate view_highlight", "Publish packet focus, optional inclusive last sequence.", dict(**ARCH, seq=integer(1), last=integer(1)), "archive_id seq")
register("view_show_analysis view_compare", "Publish analysis task focus.", TASK, "task_id")
register("view_screenshot", "Optional PNG of a visible AI Workspace with follow enabled. Requires GUI.")


# Only declarative inputs. The engine checks source-specific constraints and
# resolves archive identities, versions and evidence against its own records.
REF = dict(**ARCH, seq=integer(1), last=integer(1), evidence_id=STR)
POINT = schema(dict(x=NUM, y={"type": ["number", "null"]}, label=STR, **REF, refs=array(schema(REF), 256)), "x")
SERIES = schema(dict(name=STR, source=choice("engine ai"), color=STR, method=STR,
                     points=array(POINT, 8192), **TASK, result=choice("series rows summary comparisons"),
                     input_index=integer(0, 11), x_field=STR, y_field=STR, **WINDOW), "name source")
NOTE = schema(dict(type=choice("threshold region point"), x=NUM, x2=NUM, y=NUM, label=STR), "type label")
CHART = dict(title=STR, type=choice("line bar scatter histogram"),
             x_axis=schema(dict(kind=choice("number time category"), label=STR, unit=STR,
                                labels=array(STR, 256), alignment=STR), "kind label"),
             y_axis=schema(dict(label=STR, unit=STR), "label"), series=array(SERIES, 8),
             annotations=array(NOTE, 32, 0), experiment=STR, hypothesis=STR, bin_width=NUM, bin_origin=NUM)
register("chart_create", "Save a session chart without focusing the GUI. AI needs method and x,y points (null y breaks a line). "
         "Engine needs task_id, x_field, y_field. Histograms count raw x samples using bin_width. "
         "Declare x_axis.alignment for cross-archive time. Experiment labels and hypotheses are user supplied.",
         {**SESSION, **CHART}, "session_id title type x_axis y_axis series")
register("chart_update", "Replace supplied top-level fields only at the current version. Arrays replace in full.",
         dict(chart_id=STR, version=integer(1), **CHART), "chart_id version")
register("chart_get", "Read the saved spec, resolved data, packet links, provenance and warnings.", dict(chart_id=STR), "chart_id")
register("chart_list", "List saved charts, versions and presentation order.", SESSION, "session_id")
register("view_show_charts", "Publish ordered session charts to a following workspace. published is not proof of display.",
         dict(**SESSION, chart_ids=array(STR, 24), layout=choice("stack columns")), "session_id")


def validate(value, spec, key="arguments"):
    typ = spec["type"]
    if typ == ["number", "null"]:
        if value is None:
            return
        typ = "number"
    if typ == "object" and isinstance(value, dict):
        if "properties" in spec:
            for k in spec["required"]:
                if k not in value:
                    raise ValueError(f"missing {key}.{k}")
            for k, v in value.items():
                if k not in spec["properties"]:
                    raise ValueError(f"unknown {key}.{k}")
                validate(v, spec["properties"][k], f"{key}.{k}")
        return
    if typ == "array" and isinstance(value, list) and spec["minItems"] <= len(value) <= spec["maxItems"]:
        for v in value:
            validate(v, spec["items"], key)
        return
    if typ == "boolean" and type(value) is bool:
        return
    if (typ == "integer" and type(value) is int and value in spec.get("enum", [value])
            and spec.get("minimum", 0) <= value <= spec.get("maximum", 9007199254740991)):
        return
    if typ == "number" and type(value) in (int, float):
        return
    if typ == "string" and isinstance(value, str) and len(value) >= spec.get("minLength", 0) and value in spec.get("enum", [value]):
        return
    raise ValueError(f"invalid {key}, expected {spec}")


class Client:
    def __init__(self, engine=None, client_id=None):
        self.home = Path(os.getenv("USB_SCOPE_HOME") or Path.home() / ".usb-scope").absolute()
        binary = "UsbScopeEngine" + (".exe" if os.name == "nt" else "")
        local = Path(__file__).resolve().parent
        self.engine = engine or os.getenv("USB_SCOPE_ENGINE") or next(
            (p for p in (local / binary, local.parent / "build/qt-linux/bin" / binary) if p.exists()), binary)
        self.client = client_id or str(uuid.uuid4())
        if self.client.startswith("@"):
            raise ValueError("Reserved client name")
        self.process = None

    def launch(self):
        options = ({"creationflags": subprocess.DETACHED_PROCESS | subprocess.CREATE_NEW_PROCESS_GROUP}
                   if os.name == "nt" else {"start_new_session": True})
        self.process = subprocess.Popen([str(self.engine)], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                        stderr=subprocess.DEVNULL, **options)

    def request(self, name, args):
        self.home.mkdir(mode=0o700, parents=True, exist_ok=True)
        inbox = self.home / "in"
        inbox.mkdir(mode=0o700, exist_ok=True)
        if not (self.home / "engine.lock").exists():
            self.launch()
        uid = str(uuid.uuid4())
        src = inbox / (uid + ".json")
        tmp = src.with_suffix(".tmp")
        dst = self.home / "out" / src.name
        data = json.dumps(dict(op=name, args=args, client=self.client, created=time.time()*1000),
                          ensure_ascii=False, allow_nan=False).encode()
        if len(data) > 1024*1024:
            raise ValueError("Request exceeds 1 MiB")
        tmp.write_bytes(data)
        tmp.replace(src)
        start = time.monotonic()
        restarted = False
        while not dst.is_file():
            elapsed = time.monotonic() - start
            if src.exists() and elapsed > 1 and not restarted:
                self.launch()
                restarted = True
            if elapsed > (8 if src.exists() else 180):
                src.unlink(missing_ok=True)
                raise TimeoutError("Engine timeout. Check engine path, permissions and task_list before retrying.")
            time.sleep(.015)
        response = json.loads(dst.read_bytes())
        dst.unlink()
        if name == "view_screenshot" and response.get("requested"):
            png = dst.with_suffix(".png")
            while not png.is_file():
                if time.monotonic()-start > 4:
                    raise TimeoutError("Open AI Workspace and enable follow for screenshots")
                time.sleep(.05)
            response["png"] = base64.b64encode(png.read_bytes()).decode()
            png.unlink()
        return response

    def call(self, name, args):
        validate(args, TOOLS[name]["inputSchema"])
        args = args.copy()
        if name in ("task_wait", "capture_wait"):
            end = time.monotonic() + args.pop("timeout_ms", 30000)/1000
            while True:
                j = self.request("task_status", args)
                if j.get("status") != "running":
                    return self.request("task_result", args) if "status" in j else j
                if time.monotonic() >= end:
                    return j
                time.sleep(.12)
        default = {"retry": "retries", "timing": "timing", "hid": "reports", "request": "requests", "sof": "frames"}
        if name.endswith("_analyze") and name[:-8] in default:
            args.setdefault("series", default[name[:-8]])
        return self.request(name, args)


def serve(client):
    for line in sys.stdin.buffer:
        reply = dict(jsonrpc="2.0", id=None)
        try:
            msg = json.loads(line)
            if "id" not in msg:
                continue
            reply["id"] = msg["id"]
            method, params = msg["method"], msg.get("params", {})
            if method == "initialize":
                version = params.get("protocolVersion")
                if version not in ("2024-11-05", "2025-03-26", "2025-06-18", "2025-11-25"):
                    version = "2025-06-18"
                result = dict(protocolVersion=version, capabilities={"tools": {}},
                              serverInfo=dict(name="usb-analyzer", version="1.0"))
            elif method == "ping":
                result = {}
            elif method == "tools/list":
                result = {"tools": list(TOOLS.values())}
            elif method == "tools/call":
                try:
                    data = client.call(params["name"], params.get("arguments", {}))
                except (OSError, TypeError, KeyError, ValueError) as e:
                    data = dict(error=str(e))
                png = data.pop("png", None)
                content = [dict(type="text", text=json.dumps(data, ensure_ascii=False, separators=(",", ":")))]
                if png:
                    content.append(dict(type="image", mimeType="image/png", data=png))
                result = dict(content=content, structuredContent=data, isError=bool(data.get("error")))
            else:
                raise KeyError(method)
            reply["result"] = result
        except (KeyError, TypeError, ValueError) as e:
            reply["error"] = dict(code=-32601 if isinstance(e, KeyError) else -32600, message=str(e))
        print(json.dumps(reply, separators=(",", ":")), flush=True)


if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    cli.add_argument("--engine", help="path to UsbScopeEngine")
    cli.add_argument("--client-id", help="stable owner ID for reconnection")
    cli.add_argument("--tools", action="store_true", help="print complete tool schemas")
    cli.add_argument("--call", help="run one tool without MCP framing")
    cli.add_argument("arguments", nargs="?", default="{}")
    options = cli.parse_args()
    if options.tools:
        print(json.dumps(TOOLS, ensure_ascii=False, indent=2))
    else:
        instance = Client(options.engine, options.client_id)
        if options.call:
            print(json.dumps(instance.call(options.call, json.loads(options.arguments)), ensure_ascii=False))
        else:
            serve(instance)
