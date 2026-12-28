"""Only explicit, trusted application arguments can select Python code.
No module name comes from a capture, the device, or a JSON filter rule.
"""
import sys
from importlib import import_module
from typing import NamedTuple


class Context(NamedTuple):
    run: int
    tick_hz: int
    version: int


def resolve(spec):
    module, sep, symbol = spec.partition(":")
    if not sep or not all(s.isidentifier() for s in module.split(".")) or not symbol.isidentifier():
        raise ValueError("expected a trusted module:factory, got %r" % spec)
    try:
        factory = getattr(import_module(module), symbol)
    except Exception as exc:
        raise ValueError("cannot load %s: %s" % (spec, exc)) from exc
    if not callable(factory):
        raise ValueError("%s is not callable" % spec)
    return factory


def backend(spec):
    """A zero-argument context manager factory for an ordered duplex link."""
    if spec == "usb0":
        spec = "usbana.io.linux_usb:connect" if sys.platform.startswith("linux") else "usbana.io.winusb:connect"
    return resolve(spec)


def factories(names):
    if len(set(names)) != len(names):
        raise ValueError("duplicate decoder")
    return {name: resolve("usbana.plugins.bot:create" if name == "bot" else name)
            for name in names}


def decoders(capture, names):
    """One decoder instance per run. Never give observers the record iterator."""
    ctx = Context(capture.run, capture.hz, capture.version)
    result = {}
    for name, factory in factories(names).items():
        try:
            decoder = factory(ctx)
            if not callable(decoder):
                raise TypeError("factory must return a callable")
        except Exception as exc:
            # Isolate a failed initialization like any other decoder failure.
            def decoder(event, error=exc):
                raise error
        result[name] = decoder
    return result
