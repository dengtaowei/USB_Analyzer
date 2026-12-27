"""Build and test on the Windows workstation. No JTAG access or board reset."""
import argparse
import os
import shutil
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build" / "dma"
WORK = "Z7020_ALSA/work/uba-dma"


def call(*args, cwd=ROOT):
    subprocess.run([str(a) for a in args], cwd=str(cwd), check=True)


def simulate(vivado):
    folder = ROOT / "build" / "dma_sim"
    folder.mkdir(exist_ok=True, parents=True)
    call(vivado/"xvlog.bat", "-sv", ROOT/"rtl/frontend/ulpi_rx.sv",
         ROOT/"rtl/filter/payload_probe.sv", ROOT/"rtl/filter/usb_data_evidence.sv", ROOT/"rtl/dma/packet_encoder.sv", ROOT/"rtl/dma/stream_encoder.sv",
         ROOT/"rtl/dma/source_guard.sv", ROOT/"rtl/dma/hp_writer.sv",
         ROOT/"sim/tb_dma.sv", ROOT/"sim/tb_ports.sv", cwd=folder)
    call(vivado/"xelab.bat", "tb_ports", "-timescale", "1ns/1ps", "-s", "ports", cwd=folder)
    with (folder/"ports.txt").open("wb") as f:
        subprocess.run([str(vivado/"xsim.bat"), "ports", "-runall"], cwd=str(folder),
                       stdout=f, stderr=subprocess.STDOUT, check=True)
    if "PORTS PASS" not in (folder/"ports.txt").read_text(encoding="utf-8", errors="replace"):
        raise RuntimeError("source port or clock watchdog simulation failed")
    call(vivado/"xelab.bat", "tb_dma", "-timescale", "1ns/1ps", "-s", "sim_dma", cwd=folder)
    with (folder/"verify.txt").open("wb") as f:
        subprocess.run([str(vivado/"xsim.bat"), "sim_dma", "-runall"],
                       cwd=str(folder), stdout=f, stderr=subprocess.STDOUT, check=True)
    log = (folder/"verify.txt").read_text(encoding="utf-8", errors="replace")
    print(log[-600:])
    if "DMA PASS:" not in log or "Fatal:" in log:
        raise RuntimeError("simulation failed")
    call(vivado/"xvlog.bat", "-sv", ROOT/"rtl/filter/uba_contract.sv", ROOT/"rtl/filter/hs_idle_policy.sv",
         ROOT/"rtl/filter/data_rules.sv", ROOT/"rtl/filter/transaction_match.sv", ROOT/"rtl/filter/capture_policy.sv", ROOT/"rtl/filter/poll_summary.sv",ROOT/"rtl/filter/filter_commit.sv",
         ROOT/"sim/tb_filter_commit.sv", cwd=folder)
    call(vivado/"xelab.bat", "tb_filter_commit", "-timescale", "1ns/1ps", "-s", "filter_commit_sim", cwd=folder)
    with (folder/"idle.txt").open("wb") as f:
        subprocess.run([str(vivado/"xsim.bat"), "filter_commit_sim", "-runall"],
                       cwd=str(folder), stdout=f, stderr=subprocess.STDOUT, check=True)
    log = (folder/"idle.txt").read_text(encoding="utf-8", errors="replace")
    print(log[-600:])
    if "FILTER COMMIT PASS" not in log or "Fatal:" in log:
        raise RuntimeError("idle simulation failed")
    call(vivado/"xvlog.bat", "-sv", ROOT/"rtl/board/cdc_snapshot.sv",
         ROOT/"rtl/filter/watch_events.sv", ROOT/"rtl/filter/watch_step.sv", ROOT/"rtl/filter/watch_engine.sv",
         ROOT/"rtl/frontend/bus_monitor.sv", ROOT/"rtl/dma/bus_queue.sv", ROOT/"rtl/dma/watch_commit.sv", ROOT/"rtl/dma/capture_stream.sv", ROOT/"sim/tb_stream.sv", ROOT/"sim/tb_watch_commit.sv", cwd=folder)
    call(vivado/"xelab.bat", "tb_watch_commit", "-timescale", "1ns/1ps", "-s", "commit_sim", cwd=folder)
    with (folder/"commit.txt").open("wb") as f:
        subprocess.run([str(vivado/"xsim.bat"),"commit_sim","-runall"],cwd=str(folder),
                       stdout=f, stderr=subprocess.STDOUT, check=True)
    if "WATCH COMMIT PASS" not in (folder/"commit.txt").read_text(encoding="utf8"):
        raise RuntimeError("watch commit simulation failed")
    call(vivado/"xvlog.bat", vivado.parent/"data/verilog/src/glbl.v", cwd=folder)
    call(vivado/"xelab.bat", "tb_stream", "glbl", "-L", "xpm", "-timescale", "1ns/1ps", "-s", "stream_sim", cwd=folder)
    with (folder/"stream.txt").open("wb") as f:
        subprocess.run([str(vivado/"xsim.bat"), "stream_sim", "-runall"], cwd=str(folder),
                       stdout=f, stderr=subprocess.STDOUT, check=True)
    if "STREAM PASS" not in (folder/"stream.txt").read_text(encoding="utf-8", errors="replace"):
        raise RuntimeError("asynchronous stream simulation failed")


def hardware(vivado):
    for name, tcl in (("init", "ps/usb0/ps_init.tcl"), ("dma", "rtl/board/diag.tcl")):
        call(vivado/"vivado.bat", "-mode", "batch", "-nojournal", "-log", name+".log",
             "-source", ROOT/tcl, "-tclargs", "dma", cwd=BUILD)


def linux(builder):
    if not (BUILD/"demo.uba").exists():
        call(sys.executable, "-m", "examples.demo", "build/dma/demo.uba")
    call("ssh", "-n", builder, "mkdir -p ~/{}".format(WORK))
    files = ["ps/usb0/build.sh", "ps/usb0/usb0-init", "ps/usb0/upload.c", "ps/usb0/uan-publish",
             "ps/usb0/analyzer.sh", "ps/usb0/fit.its", "ps/src/uan_snapshot.c",
             "ps/src/uba_tx.c", "ps/include/uba_tx.h", "ps/src/uba_live.c",
             "ps/include/uba_contract.h", "ps/src/uba_policy.c", "ps/include/uba_policy.h",
             "ps/src/uba_stats.c", "ps/include/uba_stats.h", "ps/src/uba_window.c", "ps/include/uba_window.h", "ps/src/uba_capture.c", "ps/include/uba_capture.h",
             "ps/include/uba_live.h", "ps/include/uba_pages.h", "ps/src/uba_pages.c", "build/dma/demo.uba"]
    call("scp", "-q", *files, builder+":"+WORK+"/")
    call("ssh", "-n", builder, "cd ~/Z7020_ALSA && env/run.sh --arm bash /work/uba-dma/build.sh dma")
    for name in ("system.dtb", "image.ub", "u-boot.elf"):
        call("scp", "-q", builder+":"+WORK+"/out/"+name, "build/dma/")


def setting(key):
    path = ROOT/".local"/key
    return os.getenv("UBA_" + key.upper()) or (
        path.read_text(encoding="utf-8").strip() if path.is_file() else None)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("step", choices=["sim", "hardware", "linux", "all"])
    p.add_argument("--vivado", type=Path, help="Vivado bin directory")
    p.add_argument("--builder", help="SSH target for the Linux build")
    args = p.parse_args()
    if args.step in ("linux", "all"):
        args.builder = args.builder or setting("builder")
        if not args.builder or args.builder.startswith("-"):
            p.error("set --builder user@host or UBA_BUILDER")
    if args.step != "linux" and not args.vivado:
        path = setting("vivado")
        exe = shutil.which("vivado.bat")
        if not path and not exe:
            p.error("set --vivado to the Vivado bin directory or add it to PATH")
        args.vivado = Path(path) if path else Path(exe).parent
    BUILD.mkdir(parents=True, exist_ok=True)
    if args.step in ("sim", "all"):
        simulate(args.vivado)
    if args.step in ("hardware", "all"):
        hardware(args.vivado)
    if args.step in ("linux", "all"):
        linux(args.builder)


if __name__ == "__main__":
    main()
