"""Independent FS wire encoder and byte-for-byte receiver test using XSim."""
from pathlib import Path
import subprocess
from sim.filter import data, token


def bits(buf):
    for byte in buf:
        for k in range(8):
            yield (byte >> k) & 1


def waveform(raw, period=5, fault=None):
    ones, j, t = 0, 1, 0
    for bit in bits(b"\x80"+raw):
        ones = ones+1 if bit else 0
        j ^= not bit
        yield j, round(t+period)-round(t)
        t += period
        if ones == 6:
            j ^= fault != "stuff"
            yield j, round(t+period)-round(t)
            t += period
            ones = 0
    if fault == "partial":
        yield j ^ 1, 5
    yield 2, 10
    yield 1, 16


def main():
    root = Path(__file__).resolve().parents[1]
    out = root / "build" / "fs-serial-sim"
    out.mkdir(exist_ok=True, parents=True)
    v = Path((root / ".local/vivado").read_text().strip())
    expected = []
    with (out/"serial.in").open("w") as f:
        f.write("1 40\n2 140\n1 15\n")
        def emit(blob, period=5, fault=None):
            for j,n in waveform(blob,period,fault):
                f.write("%d %d\n" % (j,n))
            expected.append(blob.hex()+" "+str(int(bool(fault))))
        for period in (4.988, 5, 5.012):
            for addr in range(1,128):
                emit(token(0x69,addr,addr%16),period)
                emit(b"\x5a",period)
            emit(data(bytes(range(256))*3+bytes([255])*255),period)
            emit(data(bytes([255])*64),period)
            emit(b"\xd2",period)
        emit(b"\xc3\xff\x07",fault="stuff")
        emit(b"\xd2",fault="partial")
        emit(b"\x5a")
    def run(tool,*args):
        subprocess.run([str(v/(tool+".bat"))]+list(args),cwd=str(out),check=True)
    run("xvlog","-sv",*(str(root/p) for p in ("rtl/board/monitor_diag.v",
        "rtl/frontend/fs_serial_rx.sv","rtl/frontend/ulpi_rx.sv","sim/tb_fs_serial.sv","rtl/frontend/bus_monitor.sv","sim/tb_bus.sv")))
    run("xelab","tb_bus","-s","bus")
    run("xsim","bus","-runall")
    assert "BUS PASS" in (out/"xsim.log").read_text()
    run("xelab","tb_fs_serial","-s","serial")
    run("xsim","serial","-runall")
    assert "FSM PASS" in (out/"xsim.log").read_text()
    got=(out/"serial.out").read_text().lower().splitlines()
    assert len(got)==len(expected),(len(got),len(expected))
    for i,(actual,want) in enumerate(zip(got,expected)):
        assert actual==want,(i,actual[:40],want[:40],actual[-10:])
    print("PASS: FS serial mode transitions and %d packet vectors" % len(got))


if __name__=="__main__":
    main()
