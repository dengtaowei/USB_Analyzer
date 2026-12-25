"""Trusted example decoder. Run with --plugin examples.setup_decoder:create."""
from collections import Counter
from usbana.model import Decoded


class SetupDecoder:
    def __init__(self, context):
        self.run = context.run
        self.requests = Counter()

    def __call__(self, event):
        if not isinstance(event, Decoded) or not event.good:
            return
        if event.token != "SETUP" or event.pid != "DATA0" or len(event.payload) != 8:
            return
        data = event.payload
        key = "%02x/%02x" % (data[0], data[1])
        self.requests[key] += 1
        return dict(request=key, value=int.from_bytes(data[2:4], "little"),
                    index=int.from_bytes(data[4:6], "little"),
                    length=int.from_bytes(data[6:8], "little"))

    def summary(self):
        return dict(run=self.run, setup_requests=dict(self.requests))


def create(context):
    return SetupDecoder(context)
