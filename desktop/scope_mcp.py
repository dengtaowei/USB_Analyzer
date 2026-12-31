"""Optional stdio adapter for a visible USB Scope instance. No OS input APIs.

Run with Python 3.6+ and optionally --pid <UsbScope process id>. Only the
window's opt-in, per-process local Qt pipe is accessed. Never load image paths
supplied by a client or by the process being inspected.
"""
import argparse
import base64
import json
import sys

if __package__:
    from .scope_channel import discover, exchange
else:
    from scope_channel import discover, exchange


def image_item(raw):
    if not base64.b64decode(raw, validate=True).startswith(b"\x89PNG\r\n\x1a\n"):
        raise ValueError("Invalid window screenshot")
    return {"type": "image", "mimeType": "image/png", "data": raw}


def text_item(value):
    return {"type": "text", "text": json.dumps(value, ensure_ascii=False, separators=(",", ":"))}


class Window:
    def __init__(self, pid=None, send=exchange, find=discover):
        self.fixed_pid = self.pid = pid
        self.send, self.find = send, find
        self.previous = None

    def call(self, name, args):
        old, self.previous = self.previous, None
        if name == "scope_observe":
            self.pid = self.fixed_pid or self.find()
            request = {"op": "observe"}
        elif name == "scope_step":
            s = old
            if not s or s.get("animating"):
                raise ValueError("Observe the visible window before choosing an action.")
            op = args["op"]
            if op not in s["commands"]:
                raise ValueError("Unknown control. Observe again for available actions.")
            if op == "stop" and not s.get("agentOwned"):
                raise ValueError("Cannot stop a manual capture")
            guard = {k: s[k] for k in ("busy", "file", "filter", "mode", "pid",
                                      "addr", "ep", "errorsOnly", "hideSof", "duration")}
            if "speed" in s:
                guard["speed"] = s["speed"]
            if "hideNak" in s:
                guard["hideNak"] = s["hideNak"]
            for key in ("workspace", "aiPackets", "aiCharts", "aiFollow", "policyPage", "policyDraft", "triggerSource", "watchEvent"):
                if key in s:
                    guard[key] = s[key]
            if op in ("aiJump", "aiOriginal", "aiBack"):
                keys = ["aiSession", "aiTask"]
                if op == "aiJump":
                    keys.append("aiEvidence")
                if op == "aiBack":
                    keys.append("aiArchive")
                guard.update({key: s[key] for key in keys})
            if "hardware" in s:
                guard["hardware"] = s["hardware"]
            # Row preview pauses auto-follow before Qt rechecks the guard.
            if op != "row":
                guard["follow"] = s["follow"]
            if not s["busy"]:
                guard.update({k: s[k] for k in ("page", "matches", "row", "seq", "bus", "streams",
                                                "streamProfile", "streamConfig", "stream", "metric", "warnings", "eventRow", "eventSeq",
                                                "audioRange", "audioSelection", "audioViewport", "audioChannel", "audioOrigin", "audioGain", "audioLoop",
                                                "audioScale", "audioLow", "audioHit",
                                                "traffic", "trafficQuery", "trafficSeq", "protocolMode",
                                                "protocolPage", "protocolSearching", "protocolNak",
                                                "protocolFold", "timing", "plotSpan", "protocolRow",
                                                "protocolRows") if k in s})
            request = dict(op=op, value=args.get("value", ""), guard=guard,
                           expect=args.get("expect", {}), frames=True)
        else:
            raise ValueError("Unknown tool")
        response = self.send(self.pid, request)
        failed = bool(response.get("error"))
        pictures = []
        for key in ("png", "beforePng", "afterPng"):
            if key in response:
                pictures.append(image_item(response.pop(key)))
        if not failed:
            if response.get("protocol") != 2 or len(pictures) != (1 if name == "scope_observe" else 2):
                raise ValueError("Expected the USB Scope visual review protocol")
            if name == "scope_step":
                if response.get("checked") is not True:
                    raise ValueError("Missing verification of the last step")
                response["commands"] = old["commands"]
            self.previous = response
        return {"isError": failed, "content": [text_item(response)] + pictures}


TOOLS = [
    {"name": "scope_observe",
     "description": "Inspect the enabled USB Scope window, controls, current state and screenshot. Review before acting.",
     "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False}},
    {"name": "scope_step",
     "description": "Perform one visible in-app action after observing. Inspect both PNGs, state and checks before the next action. On failure observe again. Use only the commands listed by scope_observe. In FILTER mode use policy filter/trigger/window/manage/cancel, triggerSource none/setup/data/bus/advanced, watchEvent for advanced steps, preview on manage, and applyPolicy to commit. preset and hardware directly apply validated policies outside the editor. Use controlTransfer with a SETUP token or DATA0 number. Read control for stages, diagnosis, next and nextSuccess. controlStage accepts setup/data/status/last/source. nextControl accepts empty or success. previewSetup accepts 8 hex bytes with ?? wildcards, or empty for the current trigger. setupTrigger applies a packet number or 8 bytes without starting capture. exportControl needs a new absolute PNG path. After open and streams on, loadStreams accepts an absolute local JSON path and waits for archive reanalysis. setStreams accepts the endpoint array directly. Read streamConfig, streamAddresses and streamCandidates for current manual settings and observed traffic. For PCM use metric 3, audioChannel all or 1-based, audioRange all or start:end (zero-based frames, exclusive end), audioViewport all or selection or start:end (view only), audioLocate data:0 / token:0 / sof:0 / packet:seq / control:seq. exportWav requires a new absolute local .wav path. Only use audioPlay or export audio when requested.",
     "inputSchema": {"type": "object", "required": ["op"], "additionalProperties": False,
                     "properties": {"op": {"type": "string"}, "value": {"oneOf": [
                         {"type": "string"}, {"type": "array", "items": {"type": "object"},
                                              "minItems": 1, "maxItems": 32}]},
                                    "expect": {"type": "object", "description": "Exact expected state fields after the action."}}}},
]


def serve(window):
    for line in sys.stdin.buffer:
        request_id = None
        try:
            msg = json.loads(line)
            if "id" not in msg:
                continue
            request_id = msg["id"]
            method, params = msg["method"], msg.get("params", {})
            if method == "initialize":
                version = params.get("protocolVersion")
                if version not in ("2024-11-05", "2025-03-26", "2025-06-18", "2025-11-25"):
                    version = "2025-03-26"
                result = {"protocolVersion": version, "capabilities": {"tools": {}},
                          "serverInfo": {"name": "usb-scope", "version": "2.0"}}
            elif method == "ping":
                result = {}
            elif method == "tools/list":
                result = {"tools": TOOLS}
            elif method == "tools/call":
                try:
                    result = window.call(params["name"], params.get("arguments", {}))
                except (OSError, ValueError, KeyError, TypeError) as e:
                    result = {"isError": True, "content": [text_item({"error": str(e)})]}
            else:
                raise KeyError("Unknown method")
            reply = {"result": result}
        except (KeyError, ValueError, TypeError) as e:
            reply = {"error": {"code": -32601 if isinstance(e, KeyError) else -32600,
                               "message": str(e)}}
        reply.update(jsonrpc="2.0", id=request_id)
        print(json.dumps(reply, separators=(",", ":")), flush=True)


if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    cli.add_argument("--pid", type=int, help="pin one visible UsbScope process ID")
    args = cli.parse_args()
    if args.pid is not None and args.pid <= 0:
        cli.error("invalid PID")
    serve(Window(args.pid))
