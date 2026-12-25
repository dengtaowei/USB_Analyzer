"""Generate or check deterministic cycle-level vectors. Run from project root."""
import sys
from pathlib import Path
from usbana.io.uan1 import read
from usbana.model import Packet

build = Path('build/sim')
build.mkdir(exist_ok=True, parents=True)
cycles, expected = [], []


def tick(drive, data=0):
    t = (1 << 32) - 10 + len(cycles)
    cycles.append("%x %02x %x" % (drive, data, t))
    return t


def packet(raw, err=False, abort=False, pause=False):
    tick(7, 0xff)  # first driven beat is turnaround
    start = tick(7, raw[0])
    if pause:
        tick(6, 0x1c)
    for b in raw[1:]:
        tick(7, b)
    if err:
        tick(6, 0x3c)
    if abort:
        tick(0)
    elif len(expected) % 2:
        tick(4)
    else:
        tick(6, 0x0c)
    tick(4)
    hits = int(raw[0] == 0x4b) | (int(len(raw) == 3) << 1) | (int(err) << 2)
    expected.append("%s %d %d %02x %d %d %d %x" %
                    (raw.hex(), len(expected)+1, start, raw[0], len(raw), err, abort, hits))


tick(4)
packet(b'\x4b\x00\x00', pause=True)
packet(b'\x4b\x00\x00', err=True)
packet(b'\xc3\x11', abort=True)
packet(bytes([0xc3]) + bytes(range(256))*4 + bytes(2))
if len(sys.argv)>2:
    with Path(sys.argv[2]).open('rb') as f:
        for obj in read(f).records:
            if isinstance(obj, Packet):
                packet(obj.raw, obj.rx_error)
if sys.argv[1] == 'generate':
    (build/'cycles.txt').write_text('\n'.join(cycles)+'\n',encoding='ascii')
elif sys.argv[1] == 'verify':
    actual = (build/'actual.txt').read_text(encoding='ascii').splitlines()
    if len(actual) != len(expected):
        raise SystemExit("packet count mismatch %d vs %d" % (len(actual),len(expected)))
    for j,(a,b) in enumerate(zip(actual,expected),1):
        if a != b:
            raise SystemExit("packet %d: %s != %s" % (j,a[:130],b[:130]))
    print("PASS: %d packets, bytes + sequence + timestamp + flags + hit bitmap" % len(expected))
else:
    raise SystemExit("expected generate or verify")
