"""Build an isolated diagnostic image in build/fsprobe, leaving release RTL alone."""
import argparse
from pathlib import Path
from shutil import copytree, copyfile

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build" / "fsprobe"


def edit(name, *changes):
    path = OUT/name
    s = path.read_text(encoding='utf8')
    for key, replacement in changes:
        if s.count(key) != 1:
            raise ValueError((path, key))
        s = s.replace(key, replacement)
    path.write_bytes(s.encode('utf8'))


def prepare():
    OUT.mkdir(exist_ok=True,parents=True)
    for name in ('rtl','ps'):
        copytree(str(ROOT/name),str(OUT/name))
    copyfile(str(Path(__file__).with_name('ulpi_probe.sv')),str(OUT/'rtl/board/ulpi_probe.sv'))
    copyfile(str(Path(__file__).with_name('probe.c')),str(OUT/'ps/usb0/probe.c'))
    edit("ps/usb0/sd-overlay.sh", ("install -m 755 sd-listen", """mkdir -p sd/overlay/usr/bin
arm-linux-gnueabihf-gcc -std=c11 -O2 -Wall -Wextra -Werror -static -s probe.c -o sd/overlay/usr/bin/fs-probe
install -m 755 sd-listen"""), ("find etc -type", "find etc usr -type"))
    edit("rtl/board/diag.tcl", ("read_verilog -sv $here/cdc_snapshot.sv",
        "read_verilog -sv [list $here/cdc_snapshot.sv $here/ulpi_probe.sv]"))
    edit("rtl/board/monitor_diag.v",
        ("input serial_request,", "input serial_request,term_request,otg_request,"),
        ("{6'b010010,speed}", "{5'b01001,(term_request && cfg==1 && speed==1 && !serial_request),speed}"),
        ("TermSelect=0","TermSelect selectable only in FS byte mode"),
        ("reg [7:0] fc=0,otg=0;", """reg [7:0] fc=0,otg=0;
 // UltraEmbedded FS comparison. Select only after entering non-driving mode.
 // Neither choice can enable any VBUS control bit.
 wire [7:0] otg_ctrl=(otg_request && cfg==1 && speed==1 && !serial_request) ? 8'h06 : 8'h00;"""),
        ("0: dout=function_ctrl;", "0: dout=function_ctrl;\n    1: dout=otg_ctrl;"),
        ("otg!=0", "otg!=otg_ctrl"))
    edit("rtl/board/top.v",
        ("reg serial_fs=0;", """reg serial_fs=0;
 reg [2:0] experiment=0;
 reg [7:0] arm=0;
 wire [7:0] probe_arm;
 wire [255:0] probe_stats,probe_status;
 wire term_request,hold_event,otg_request;
 wire [31:0] probe_data;
 wire sample270,pclk270;"""),
        (".CLKOUT0_DIVIDE_F(15.0)) deskew", ".CLKOUT0_DIVIDE_F(15.0),.CLKOUT1_DIVIDE(15),.CLKOUT1_PHASE(270.0)) deskew"),
        (".CLKOUT0(uclk),",".CLKOUT0(uclk),.CLKOUT1(sample270),"),
        ("BUFG bp(", "BUFG bp270(.I(sample270),.O(pclk270));\n BUFG bp("),
        ("#(.WIDTH(6)) phy_command", "#(.WIDTH(17)) phy_command"),
        (".src({serial_fs,control}),.dst({serial_request,phy_control})", """.src({arm,experiment,serial_fs,control}),
    .dst({probe_arm,otg_request,hold_event,term_request,serial_request,phy_control})"""),
        ("phy_control,serial_request,serial_hold", "phy_control,serial_request,term_request,otg_request,serial_hold"),
        ("wire [191:0] diag;", """wire [191:0] diag;
 ulpi_probe scope(.clk(pclk),.clk270(pclk270),.resetn(release_q[3]),
    .enable(status[0] && status[4] && !serial_active),.arm(probe_arm),
    .dir(ULPI_DIR),.nxt(ULPI_NXT),.din(din),.oe(oe),.stp(ULPI_STP),
    .stats(probe_stats),.sys(clk),.index(addr[12:2]),.q(probe_data));
 cdc_snapshot #(.WIDTH(256)) scope_snapshot(.src_clk(pclk),.dst_clk(clk),
    .src(probe_stats),.dst(probe_status));
 // Only translate HostDisconnect for the old RXCMD decoder. No data
 // rewrite during NXT, register reads, HS or serial capture.
 wire fix_event=hold_event && status[4] && status[0] && !serial_active &&
    ULPI_DIR && !ULPI_NXT && din[5:4]==2'b10;
 wire [7:0] tap_data=fix_event ? {din[7:6],2'b01,din[3:0]} : din;"""),
        ("control<=1; serial_fs<=0;","control<=1; serial_fs<=0; experiment<=0; arm<=0;"),
        ("&& wr && wd<=1) serial_fs<=wd[0];", """&& wr &&
        (wd==1 || (wd & ~32'h1c)==0)) {experiment,serial_fs}<={wd[4:2],wd[0]};
    else if(addr==32'h43d4005c && wr && wd<256) arm<=wd[7:0];
    else if(!wr && addr[31:5]==(32'h43d40300>>5)) rd<=probe_status[addr[4:2]*32+:32];
    else if(!wr && addr[31:13]==(32'h43d42000>>13)) rd<=probe_data;"""),
        ("6: rd<={30'b0,d2[40],serial_fs};", """6: rd<={27'b0,experiment,d2[40],serial_fs};
     23: rd<={24'b0,arm};
     15: rd<=32'h50524231;"""))
    edit("rtl/dma/registers.vh", ("fs_data : din","fs_data : tap_data"))
    edit("ps/src/uba_live.c",
         ("uint32_t status=r[2];", "if(fs) return listener_ok(r,fs);\n    uint32_t status=r[2];"),
         ("return r[1]==fs && (r[2]&~12u)==(fs?0x00498811u:0x00488801u)",
          """unsigned sel = r[6];
    unsigned fc = (sel&4) ? 0x004d8811u : 0x00498811u;
    if (sel&16) fc |= 0x06000000u;
    return r[1]==fs && (r[2]&~12u)==(fs?fc:0x00488801u)"""))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work", type=Path, default=OUT)
    OUT = parser.parse_args().work.resolve()
    prepare()
