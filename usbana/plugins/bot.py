"""Sample signature decoder, no interface discovery or SCSI execution."""
from ..model import Decoded


def annotate(event):
    if not isinstance(event, Decoded) or event.token != "OUT" or not event.ep:
        return
    data = event.payload
    if data and len(data) == 31 and data[:4] == b"USBC" and 1 <= data[14] <= 16:
        return "CBW candidate tag=%08x opcode=%02x" % (int.from_bytes(data[4:8], "little"), data[15])


def create(context):
    return annotate
