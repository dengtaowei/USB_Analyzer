"""Drive a single Linux test peripheral through runtime suspend and resume.

Run on the USB host, not on the analyzer. No access to USB payloads.
"""
import argparse
from contextlib import ExitStack
from pathlib import Path
import re
import time


def cycle(port, identity, hold_ms=350, timeout_ms=3000, release_hid=False,
          root=Path("/sys/bus/usb")):
    if not re.fullmatch(r"[1-9]\d*-[1-9]\d*(?:\.[1-9]\d*)*", port):
        raise ValueError("specify a physical USB port, e.g. 1-4")
    if not re.fullmatch(r"[\da-fA-F]{4}:[\da-fA-F]{4}", identity):
        raise ValueError("expected VID:PID")
    if not (10 <= hold_ms <= 30000 and 100 <= timeout_ms <= 30000):
        raise ValueError("invalid hold or timeout")
    device = root/"devices"/port

    def read(name):
        return (device/name).read_text().strip()

    original = read("devnum")

    def check():
        if (read("idVendor")+":"+read("idProduct") != identity.lower() or
                read("devnum") != original):
            raise RuntimeError("device missing or changed")

    def set_power(key, value):
        check()
        (device/"power"/key).write_text(value)

    def reattach(interface):
        check()
        if not (interface/"driver").exists():
            (root/"drivers/usbhid/bind").write_text(interface.name)
        if (interface/"driver").resolve().name != "usbhid":
            raise RuntimeError("check HID binding on " + interface.name)

    def wait(state):
        deadline = time.monotonic() + timeout_ms/1000
        while True:
            check()
            actual = read("power/runtime_status")
            if actual == state:
                print("%.6f %s %s %s Mb/s %s" %
                      (time.monotonic(), port, identity, read("speed"), actual), flush=True)
                return
            if time.monotonic() >= deadline:
                raise RuntimeError("expected %s, observed %s" % (state, actual))
            time.sleep(.01)

    check()
    interfaces = sorted(device.glob(port+":*"))
    if not interfaces or any(read(p.name+"/bInterfaceClass") in ("08", "09") for p in interfaces):
        raise ValueError("select a connected test peripheral other than storage or a hub")
    if release_hid and any((p/"driver").resolve().name != "usbhid" for p in interfaces):
        raise ValueError("--release-hid requires every interface bound to usbhid")
    control = read("power/control")
    delay = read("power/autosuspend_delay_ms")
    with ExitStack() as restore:
        restore.callback(set_power, "control", control)
        restore.callback(set_power, "autosuspend_delay_ms", delay)
        set_power("control", "on")
        wait("active")
        if release_hid:
            for p in interfaces:
                check()
                restore.callback(reattach, p)
                (root/"drivers/usbhid/unbind").write_text(p.name)
        # Wake before reattaching drivers, including on timeout/interrupt.
        restore.callback(set_power, "control", "on")
        time.sleep(.1)
        set_power("autosuspend_delay_ms", "100")
        set_power("control", "auto")
        wait("suspended")
        time.sleep(hold_ms/1000)
        if read("power/runtime_status") != "suspended":
            raise RuntimeError("unexpected early wakeup")
        set_power("control", "on")
        wait("active")
        time.sleep(.1)
    print("restored", port, read("power/control"), read("power/autosuspend_delay_ms"))


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("port")
    ap.add_argument("identity", help="VID:PID")
    ap.add_argument("--hold-ms", type=int, default=350)
    ap.add_argument("--timeout-ms", type=int, default=3000)
    ap.add_argument("--release-hid", action="store_true",
                    help="temporarily disconnect input drivers of a dedicated HID test device")
    cycle(**vars(ap.parse_args()))
