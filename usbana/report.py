"""Output sinks do not affect capture eligibility or rule matching."""
import csv
import json
from .io.pcapng import Writer
from .model import Notice
from .windows import Windows


class Report:
    def __init__(self, stack, path, hz, idle=False):
        self.windows = None
        if idle:
            self.windows = Windows(stack.enter_context(
                (path/"seconds.jsonl").open("x", encoding="utf-8")), hz)
            stack.callback(self.windows.flush)
        self.pcap = Writer(stack.enter_context((path/"trace.pcapng").open("xb")), hz)
        self.rows = csv.writer(stack.enter_context((path/"timeline.csv").open("x", encoding="utf-8", newline="")))
        self.rows.writerow(("seq","ticks","pid","token_seq","token","addr","ep","length",
                            "check","rx_error","frame","rules","annotations","raw_hex"))
        self.index = stack.enter_context((path/"events.jsonl").open("x",encoding="utf-8"))
        self.frame = 0

    def emit(self, event, hits, notes):
        if self.windows is not None:
            self.windows.feed(event)
        if isinstance(event, Notice):
            record = event.as_event()
            if notes:
                record["annotations"] = notes
        else:
            p = event.packet
            self.frame += 1
            self.pcap.write(p)
            self.rows.writerow((p.seq,p.ticks,event.pid,event.token_seq,event.token,
                                event.addr,event.ep,len(event.payload) if event.payload is not None else None,
                                event.check,int(p.rx_error),event.frame,"|".join(hits),
                                json.dumps(notes,ensure_ascii=False) if notes else "",p.raw.hex()))
            if not hits and not notes and event.good:
                return
            record = dict(seq=p.seq,ticks=p.ticks,pcap_frame=self.frame,check=event.check,
                          rx_error=p.rx_error,hits=hits,annotations=notes)
        print(json.dumps(record,ensure_ascii=False), file=self.index)
