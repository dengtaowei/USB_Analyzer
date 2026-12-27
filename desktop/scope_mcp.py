"""Optional stdio adapter for a visible USB Scope instance. No OS input APIs.

Run with Python 3.6+ and optionally --pid <UsbScope process id>. Only the
window's opt-in, per-process local Qt pipe is accessed. Never load image paths
supplied by a client or by the process being inspected.
"""
import argparse
import base64
import glob
import json
import sys


def exchange(pid, request):
    wire = (json.dumps(request, ensure_ascii=False) + "\n").encode("utf-8")
    if len(wire) > 8192:
        raise ValueError("Request too large")
    with open(r"\\.\pipe\UsbScope-UI-%d" % pid, "r+b", buffering=0) as pipe:
        if pipe.write(wire) != len(wire):
            raise OSError("Short command write")
        data = bytearray()
        while not data.endswith(b"\n"):
            chunk = pipe.read(65536)
            if not chunk:
                raise OSError("Disconnected. Check the AI toggle and observe again.")
            data.extend(chunk)
            if len(data) > 48 * 1024 * 1024:
                raise ValueError("Window response too large")
        return json.loads(data)


def image_item(raw):
    if not base64.b64decode(raw, validate=True).startswith(b"\x89PNG\r\n\x1a\n"):
        raise ValueError("Invalid window screenshot")
    return {"type": "image", "mimeType": "image/png", "data": raw}


def discover():
    pipes = glob.glob(r'\\.\pipe\UsbScope-UI-*')
    ids = {int(p.rsplit("-", 1)[-1]) for p in pipes if p.rsplit("-", 1)[-1].isdigit()}
    if len(ids) != 1:
        raise ValueError("Enable AI in one USB Scope window, or select it with --pid.")
    return ids.pop()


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
            if "retention" in s:
                guard["retention"] = s["retention"]
            if "hardware" in s:
                guard["hardware"] = s["hardware"]
            # Row preview pauses auto-follow before Qt rechecks the guard.
            if op != "row":
                guard["follow"] = s["follow"]
            if not s["busy"]:
                guard.update({k: s[k] for k in ("page", "matches", "row", "seq", "bus", "streams",
                                                "stream", "metric", "warnings", "eventRow", "eventSeq",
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
     "description": "Perform one visible in-app action after observing. Inspect both PNGs, state and checks before the next action. On failure observe again. Use only the commands listed by scope_observe.",
     "inputSchema": {"type": "object", "required": ["op"], "additionalProperties": False,
                     "properties": {"op": {"type": "string"}, "value": {"type": "string"},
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
