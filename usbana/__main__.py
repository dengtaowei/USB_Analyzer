"""Command line composition root. No device access on import or replay."""
import argparse
import json
from contextlib import ExitStack
from pathlib import Path
from .extensions import backend, decoders
from .model import SPEEDS
from .io import blocks, uan1
from .filters import compile_rules
from .pipeline import analyze
from .report import Report
from .hardware import encode, PRESETS


def main():
    parser = argparse.ArgumentParser(prog="python -m usbana")
    commands = parser.add_subparsers(dest="command")
    record = commands.add_parser("record", help="stream PL DMA to a new archive over PS USB0")
    record.add_argument("target", type=Path)
    record.add_argument("--run", required=True, type=int)
    record.add_argument("--ms", type=int, default=5000)
    record.add_argument("--speed", choices=["hs", "fs"], default="hs", help="monitored bus speed (480 or 12 Mb/s)")
    record.add_argument("--profile", choices=["raw", "filter"],
                        help="default raw, filter defaults to lossless NAK compression")
    record.add_argument("--segments", type=int, default=1, help="independent rearmed captures with a timing manifest")
    record.add_argument("--reload", action="store_true", help="reload steps from --hardware between blocks")
    record.add_argument("--selftest", action="store_true", help="use internal periodic ACK source")
    policy = record.add_mutually_exclusive_group()
    policy.add_argument("--preset", choices=list(PRESETS), help="FILTER preset, implies filter mode")
    policy.add_argument("--hardware", type=Path, help="FILTER policy JSON, implies filter mode")
    record.add_argument("--wireshark", action="store_true",
                        help="launch live Wireshark, excluding SOF from the view by default")
    record.add_argument("--include-sof", action="store_true",
                        help="send retained SOF packets to --wireshark too")
    record.add_argument("--rules", type=Path, help="follow the archive in a separate filter process")
    record.add_argument("--out", type=Path, help="new folder for live hits and progress")
    pull = commands.add_parser("pull", help="receive and verify one UBA1 upload")
    pull.add_argument("target", type=Path)
    for cmd in (record, pull):
        cmd.add_argument("--backend", default="usb0", help="usb0 or trusted module:connect")
    pull.add_argument("--run", type=int, help="reject a stale snapshot with a different run ID")
    pack = commands.add_parser("pack", help="legacy UAN1 BRAM to framed UBA1")
    pack.add_argument("source",type=Path)
    pack.add_argument("target",type=Path)
    pack.add_argument("--speed",choices=SPEEDS,required=True)
    pack.add_argument("--run",type=int,default=1)
    replay = commands.add_parser("replay", help="one pass, optional filters/plugins and export")
    replay.add_argument("source",type=Path)
    replay.add_argument("--legacy",choices=SPEEDS,help="read raw UAN1 BRAM, specify bus speed")
    replay.add_argument("--rules",type=Path)
    replay.add_argument("--out",type=Path,help="new or empty report directory")
    for cmd in (record, replay):
        cmd.add_argument("--plugin", action="append", default=[], help="bot or trusted module:create")
    bus = commands.add_parser("bus", help="list bus intervals as JSON lines, including HS blind time")
    bus.add_argument("archive", type=Path)
    args = parser.parse_args()
    if not args.command:
        parser.error("choose record, pull, pack, replay or bus")
    try:
        if args.command == "bus":
            from .core.bus import intervals
            with args.archive.open("rb") as stream:
                for row in intervals(blocks.read(stream)):
                    print(json.dumps(row))
                if stream.read(1):
                    raise ValueError("trailing bytes after LAST")
            return
        if args.command == "record":
            from .io import live
            bank = encode(PRESETS[args.preset]) if args.preset else None
            if args.hardware:
                bank = encode(json.loads(args.hardware.read_text(encoding="utf-8-sig")))
            if bank and args.profile == "raw" or args.selftest and (bank or args.profile == "filter"):
                raise ValueError("hardware filtering cannot be combined with raw or selftest")
            connect = backend(args.backend)
            if (args.rules or args.plugin) and not args.out:
                raise ValueError("live rules and decoders require --out")
            if args.include_sof and not args.wireshark:
                raise ValueError("--include-sof requires --wireshark")
            view = None
            if args.wireshark:
                from .wireshark import Wireshark
                view = Wireshark(args.include_sof)
            observer = None
            if args.out:
                from .live_filter import LiveFilter
                spec = json.loads(args.rules.read_text(encoding="utf-8")) if args.rules else []
                observer = LiveFilter(spec, args.out, args.plugin)
            from .io.series import record_series
            observers = tuple(o for o in (view, observer) if o is not None)
            if args.reload and (not args.hardware or len(bank)!=264):
                raise ValueError("--reload requires --hardware with watch steps")
            if args.segments != 1 and (observers or args.reload or args.selftest or not bank):
                raise ValueError("segments require a hardware policy and a separate offline analysis")
            with connect() as link:
                stats = record_series(link, args.target, args.run, args.ms, args.segments,
                                      args.selftest, observers or None, args.profile, bank,
                                      args.hardware if args.reload else None, speed=args.speed)
            if view is not None:
                stats["wireshark"] = view.result
            if observer is not None:
                stats["filter"] = observer.publish()
            print(json.dumps(stats, sort_keys=True))
            return
        if args.command == "pull":
            from .io import upload
            with backend(args.backend)() as link:
                info = upload.receive(link, args.target, expected_run=args.run)
                info.update(backend=args.backend, max_packet=getattr(link, "maxpacket", None))
            print(json.dumps(info, sort_keys=True))
            return
        with ExitStack() as stack:
            source = stack.enter_context(args.source.open("rb"))
            if args.command == "pack":
                if not 0 < args.run < 2**64:
                    raise ValueError("run must be a positive uint64")
                capture = uan1.read(source,SPEEDS[args.speed],args.run)
                dest = stack.enter_context(args.target.open("xb"))
                for block in blocks.blocks(capture):
                    dest.write(block)
                return
            capture = uan1.read(source,SPEEDS[args.legacy]) if args.legacy else blocks.read(source)
            rules = compile_rules(json.loads(args.rules.read_text(encoding="utf-8"))) if args.rules else ()
            plugins = decoders(capture, args.plugin)
            options = {}
            if args.out:
                args.out.mkdir(parents=True,exist_ok=True)
                if any(args.out.iterdir()):
                    raise ValueError("report directory is not empty")
                options["emit"] = Report(stack, args.out, capture.hz, capture.version == 2).emit
            result = analyze(capture,rules,plugins,**options)
            if not args.legacy and source.read(1):
                raise ValueError("trailing bytes after LAST")
        summary = json.dumps(result,ensure_ascii=False,indent=2,sort_keys=True)
        if args.out:
            with (args.out/"summary.json").open("x",encoding="utf-8") as out:
                print(summary,file=out)
        print(summary)
    except (OSError,ValueError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
