"""Linux PS USB0 backend. Only live connections need PyUSB."""
from contextlib import contextmanager, ExitStack
from .usb_policy import bulk_endpoints
from .usb_devices import NAV7020


class Link:
    def __init__(self, device, interface, timeout):
        self.device = device
        self.timeout = timeout
        self.pipes, self.maxpacket = bulk_endpoints(
            (ep.bEndpointAddress, (ep.bmAttributes & 3) == 2, ep.wMaxPacketSize) for ep in interface)

    def read(self, size):
        return bytes(self.device.read(self.pipes[128], size, timeout=self.timeout))

    def write(self, data):
        if self.device.write(self.pipes[0], data, timeout=self.timeout) != len(data):
            raise OSError("short USB request")


def _select(usb, spec, stack):
    matches = []
    failure = None
    for dev in usb.core.find(find_all=True, idVendor=spec.vid, idProduct=spec.pid):
        # Reading a string descriptor may itself open the device. Only keep
        # matching handles, and isolate errors from unrelated USB gadgets.
        try:
            serial = dev.serial_number
        except (OSError, ValueError) as exc:
            failure = exc
            usb.util.dispose_resources(dev)
            continue
        if serial == spec.serial:
            stack.callback(usb.util.dispose_resources, dev)
            matches.append(dev)
        else:
            usb.util.dispose_resources(dev)
    if not matches and failure:
        raise OSError("cannot identify %s, check USB permissions and udev rules (%s)" %
                      (spec.serial, failure)) from failure
    return spec.unique(matches)


@contextmanager
def connect(spec=NAV7020):
    try:
        import usb.core
        import usb.util
    except ImportError as exc:
        raise OSError("install python3-usb (PyUSB) for Linux USB0 capture") from exc

    with ExitStack() as stack:
        dev = _select(usb, spec, stack)
        interfaces = list(dev.get_active_configuration())
        if len(interfaces) != 1 or interfaces[0].bInterfaceClass != 0xff or interfaces[0].bNumEndpoints != 2:
            raise ValueError("expected one vendor-specific USB0 interface")
        interface = interfaces[0]
        link = Link(dev, interface, spec.timeout_ms)
        usb.util.claim_interface(dev, interface.bInterfaceNumber)
        yield link
