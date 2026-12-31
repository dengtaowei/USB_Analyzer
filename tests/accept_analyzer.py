"""Strict host-only acceptance. Run from a checkout with freshly built binaries."""
import argparse
import io
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))


def idle_page(exe):
    from usbana.io import blocks
    # A single filtered SOF, end marker and zero padding in a simulated HP page.
    page = [0xd000000000000000, 0xd100000000000000, 0xd200000010000000, 0xff00000000000000]
    raw = " ".join(map(hex, page + [0]*508)).encode()
    data = subprocess.run([exe], input=raw, stdout=subprocess.PIPE, check=True, timeout=10).stdout
    capture = blocks.read(io.BytesIO(data))
    records = list(capture.records)
    if (capture.version != 2 or len(records) != 1 or records[0].reason != "filtered"
            or records[0].detail.sof != 1 or records[0].detail.last_seq != 1):
        raise SystemExit("idle_pages emitted an unexpected UBA2 vector")
    print("idle_pages filtered SOF PASS", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin-dir", type=Path, required=True)
    parser.add_argument("--session-test", type=Path, required=True)
    parser.add_argument("--idle-pages", type=Path, required=True)
    args = parser.parse_args()
    ext = ".exe" if os.name == "nt" else ""
    gui, engine = [args.bin_dir.resolve()/(name+ext) for name in ("UsbScope", "UsbScopeEngine")]
    for path in (gui, engine, args.session_test, args.idle_pages):
        if not path.is_file() or not os.access(path, os.X_OK):
            parser.error(f"missing executable {path}")
    os.environ.pop("USB_SCOPE_LIVE", None)
    with tempfile.TemporaryDirectory() as private:
        os.environ.update(USB_SCOPE_ENGINE=str(engine), USB_SCOPE_EXE=str(gui), USB_SCOPE_GUI_EXE=str(gui),
                          USB_SCOPE_HOME=private, QT_QPA_PLATFORM="offscreen", XDG_RUNTIME_DIR=private,
                          XDG_DATA_HOME=private, XDG_CONFIG_HOME=private)
        subprocess.run([args.session_test.resolve()], env=dict(os.environ, HOME=private), timeout=60, check=True)
        idle_page(args.idle_pages.resolve())
        suite = unittest.TestSuite()
        for name in ("test_analyzer", "test_analyzer_integrity", "test_charts", "test_contract", "test_scope_mcp", "test_platforms"):
            tests = unittest.defaultTestLoader.loadTestsFromName(name)
            if not tests.countTestCases():
                raise SystemExit(f"No cases loaded for {name}")
            suite.addTests(tests)
        result = unittest.TextTestRunner(verbosity=2).run(suite)
        allowed = {"test_analyzer.EngineTests.test_live", "test_analyzer.WorkspaceTests.test_coexistence"}
        if not sys.platform.startswith("linux"):
            allowed.add("test_platforms.HostTests.test_unix_stale_socket_is_ignored")
        skipped = {test.id() for test, _ in result.skipped}
        if not result.wasSuccessful() or skipped - allowed or result.testsRun <= len(skipped):
            raise SystemExit("Offline acceptance failed or a required case was skipped")


if __name__ == "__main__":
    main()
