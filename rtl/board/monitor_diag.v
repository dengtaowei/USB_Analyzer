// USB3300 passive receiver. No USB TX commands, no VBUS drive.
// Legacy UAN1 snapshot bridge with diagnostic counters. See docs/ps-usb0.md.
module monitor_diag(
 input pclk, resetn, dir, nxt, input [7:0] din,
 output reg [7:0] dout, output stp, output oe,
 input [4:0] control, output [31:0] status, output [31:0] ident,
 output [31:0] activity, output [31:0] count,
 output we, output [13:0] index, output [63:0] record, output [191:0] diag
);
 (* ASYNC_REG="TRUE" *) reg [4:0] meta=0, cfg=0;
 always @(posedge pclk) begin meta<=control; cfg<=meta; end
 reg [1:0] speed=1;
 wire [7:0] function_ctrl={6'b010010,speed}; // SuspendM=1, OpMode=01, TermSelect=0
 localparam START=0, GAP=1, CMD=2, WDATA=3, STOP=4, TURN=5, RDATA=6,
            CHECK=7, LISTEN=8, FAIL=9;
 reg [3:0] state=START;
 reg [4:0] step=0;
 reg [7:0] ifc=0,rise=0,fall=0,usbstat=0,line=0;
 reg [31:0] dirs=0,bytes_seen=0,cmds=0,nxts=0;
 reg restore=0;
 assign diag={nxts,cmds,bytes_seen,dirs,24'b0,line,usbstat,fall,rise,ifc};
 reg [15:0] delay_cnt=0, watchdog=0;
 reg [7:0] fc=0,otg=0;
 reg [31:0] ids=0;
 reg prev_dir=0;
 assign ident=ids;
 assign stp=state==START || state==STOP;
 // Turnaround: release immediately on DIR, wait a full cycle on its fall.
 assign oe=!dir && !prev_dir && state!=START;
 always @* begin
   dout=0;
   if(state==CMD) case(step)
    0: dout=8'h84;
    1: dout=8'h8a;
    2: dout=8'hc4;
    3: dout=8'hca;
    4: dout=8'hc0;
    5: dout=8'hc1;
    6: dout=8'hc2;
    7: dout=8'hc3;
    8: dout=8'hc7;
    9: dout=8'hcd;
   10: dout=8'hd0;
   11: dout=8'hd3;
   12: dout=8'hd5;
   13: dout=8'h84;
   14: dout=8'h87;
   15: dout=8'h8d;
   16: dout=8'h90;
    default: dout=0;
   endcase
   if(state==WDATA) case(step)
    0: dout=function_ctrl;
    13: dout=8'h69; // FS, non-driving, PHY soft reset, SuspendM
    15,16: dout=8'h1f;
    default: dout=0; // OTG Control or Interface Control
   endcase
 end
 always @(posedge pclk) begin
  prev_dir<=dir;
  if(cfg!=11) restore<=0;
  if(!resetn) begin
    state<=START; delay_cnt<=0; watchdog<=0; step<=0; ids<=0; fc<=0; otg<=0; restore<=0;
  end else begin
   if(state==START || state==LISTEN || state==FAIL) watchdog<=0;
   else watchdog<=watchdog+1'b1;
   case(state)
    START: begin
     speed<=cfg[1:0]==3 ? 1:cfg[1:0];
     delay_cnt<=delay_cnt+1'b1;
     if(&delay_cnt) state<=GAP;
    end
    GAP: if(dir || prev_dir || nxt) delay_cnt<=0;
         else if(delay_cnt==5) begin
           delay_cnt<=0;
           state<=CMD;
         end else delay_cnt<=delay_cnt+1'b1;
    CMD: if(dir) state<=GAP;
         else if(nxt) state<=(step<2 || step>=13) ? WDATA:TURN;
    WDATA: if(dir) state<=FAIL; else if(nxt) state<=STOP;
    STOP: begin
     if(step==16) begin step<=0; state<=GAP; end
     else begin step<=step+1'b1; state<=GAP; end
    end
    TURN: if(dir) state<=RDATA;
    RDATA: if(!dir || nxt) state<=FAIL; else begin
     case(step)
      2: fc<=din;
      3: otg<=din;
      4: ids[7:0]<=din;
      5: ids[15:8]<=din;
      6: ids[23:16]<=din;
      7: ids[31:24]<=din;
      8: ifc<=din;
      9: rise<=din;
      10: fall<=din;
      11: usbstat<=din;
      12: line<=din;
     endcase
     if(step==12) begin step<=8; state<=CHECK; end
     else begin step<=step+1'b1; state<=GAP; end
    end
    CHECK: state<=(fc==function_ctrl && otg==0 && ids==32'h00040424) ? LISTEN:FAIL;
    LISTEN,FAIL: if(cfg==11 && !restore) begin
      restore<=1; speed<=1; step<=13; state<=GAP; delay_cnt<=0;
    end else if(!cfg[2] && cfg[1:0]!=speed && cfg[1:0]!=3) begin
      speed<=cfg[1:0]; state<=GAP; step<=0; delay_cnt<=0;
    end
    default: state<=FAIL;
   endcase
   if(&watchdog) state<=FAIL;
  end
 end
 // DIR/NXT are sampled together with the byte. Ignore turnaround and
 // register reads. While NXT=0 a receive command may end or pause a packet.
 reg [7:0] rxcmd=0;
 reg [31:0] stamp=0;
 reg [14:0] used=0;
 reg [15:0] packets=0;
 reg in_pkt=0, err=0, triggered=0, saving=0;
 wire active=state==LISTEN;
 wire byte_valid=active && dir && prev_dir && nxt;
 wire cmd_valid=active && dir && prev_dir && !nxt;
 wire last=in_pkt && (!dir || (cmd_valid && !din[4]));
 wire first=byte_valid && !in_pkt;
 wire capture=active && cfg[2] && !cfg[3];
 wire match=triggered || !cfg[4] || din==8'h2d; // wait for SETUP
 wire take=first ? match:saving;
 assign we=capture && !used[14] && take && (byte_valid || last);
 assign index=used[13:0];
 assign record={stamp,21'b0,err,last,first,byte_valid ? din:8'b0};
 assign count={packets,1'b0,used};
 assign status={otg,fc,step[3:0],state,2'b0,speed,used[14],triggered,capture,active};
 assign activity={stamp[27:4],rxcmd};
 always @(posedge pclk) begin
  if(!active || cfg[3]) begin dirs<=0; bytes_seen<=0; cmds<=0; nxts<=0; end
  else begin
   if(dir) dirs<=dirs+1'b1;
   if(nxt) nxts<=nxts+1'b1;
   if(byte_valid) bytes_seen<=bytes_seen+1'b1;
   if(cmd_valid) cmds<=cmds+1'b1;
  end
  stamp<=stamp+1'b1;
  if(cmd_valid) rxcmd<=din;
  if(!active || cfg[3]) begin
   in_pkt<=0; err<=0; used<=0; packets<=0; triggered<=0; saving<=0;
  end else begin
   if(first) begin
    in_pkt<=1; err<=0; saving<=capture && match;
    if(capture && match) triggered<=1;
   end
   if(cmd_valid && din[5:4]==3 && in_pkt) err<=1;
   if(last) begin in_pkt<=0; saving<=0; err<=0; end
   if(!capture) saving<=0;
   if(we) begin
    used<=used+1'b1;
    if(last) packets<=packets+1'b1;
   end
  end
 end
endmodule
