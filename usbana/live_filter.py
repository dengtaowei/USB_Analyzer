"""A separate reader follows the growing archive. Never run filters in USB I/O."""
from collections import Counter
from contextlib import contextmanager, ExitStack
import json
import multiprocessing
import time

from .extensions import decoders, factories
from .filters import compile_rules
from .io import blocks
from .io.live import Tail
from .model import Notice, FilteredSpan
from .windows import Windows
from .pipeline import analyze


def _worker(path, directory, rules, plugins, done, idle):
    try:
        with ExitStack() as stack, path.open("rb", buffering=0) as raw, (directory / "hits.jsonl").open(
                "x", encoding="utf-8") as log:
            capture = blocks.read(Tail(raw, done))
            counts = Counter({rule.name: 0 for rule in rules})
            packets = filtered = 0
            windows = None
            if idle:
                windows = Windows(stack.enter_context(
                    (directory/"seconds.jsonl").open("x", encoding="utf-8")), capture.hz)
            next_update = 0

            def progress(state):
                log.flush()
                tmp = directory / "progress.tmp"
                tmp.write_text(json.dumps(dict(state=state, run=capture.run,
                    packets=packets, filtered_packets=filtered, rule_hits=counts), ensure_ascii=False), encoding="utf-8")
                tmp.replace(directory / "progress.json")

            def emit(event, hits, notes):
                nonlocal packets, next_update, filtered
                if windows is not None:
                    windows.feed(event)
                if isinstance(event, Notice):
                    if isinstance(event.detail, FilteredSpan):
                        filtered += event.detail.packets
                    entry = event.as_event()
                    if notes:
                        entry["annotations"] = notes
                    print(json.dumps(entry), file=log)
                    if time.monotonic() >= next_update:
                        progress("reading")
                        next_update = time.monotonic()+0.5
                    return
                packets += 1
                if hits or notes or not event.good:
                    counts.update(hits)
                    p = event.packet
                    print(json.dumps(dict(seq=p.seq, ticks=p.ticks, pid=event.pid,
                                          addr=event.addr, ep=event.ep, check=event.check,
                                          rx_error=p.rx_error, hits=hits, annotations=notes)), file=log)
                if packets % 128 == 1 and time.monotonic() >= next_update:
                    progress("reading")
                    next_update = time.monotonic() + 0.5

            summary = analyze(capture, rules, decoders(capture, plugins), emit=emit)
            if windows is not None:
                windows.flush()
            progress("decoded")
            (directory / "decoded.tmp").write_text(json.dumps(summary, indent=2),
                                                   encoding="utf-8")
    except Exception as exc:
        (directory / "filter_error.txt").write_text(str(exc), encoding="utf-8")


class LiveFilter:
    def __init__(self, spec, directory, plugins=()):
        self.plugins = tuple(plugins)
        factories(self.plugins)  # validate imports before starting a capture
        self.rules = compile_rules(spec)
        self.directory = directory
        directory.mkdir(parents=True, exist_ok=False)

    @contextmanager
    def follow(self, path, idle=False):
        # spawn also avoids inheriting WinUSB handles or open file buffers.
        ctx = multiprocessing.get_context("spawn")
        done = ctx.Event()
        process = ctx.Process(target=_worker, args=(path, self.directory, self.rules, self.plugins, done, idle))
        process.start()
        try:
            yield
        finally:
            done.set()
            process.join(30)
            if process.is_alive():
                process.terminate()
                process.join()
                (self.directory / "filter_error.txt").write_text(
                    "Filter fell behind. Replay the saved archive.", encoding="utf-8")

    def publish(self):
        result = self.directory / "decoded.tmp"
        if not result.exists():
            return {"error": "filter incomplete, replay the raw archive"}
        final = self.directory / "summary.json"
        result.rename(final)
        return json.loads(final.read_text(encoding="utf-8"))
