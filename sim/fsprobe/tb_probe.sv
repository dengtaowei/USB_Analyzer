// Deterministic pin traffic. Both RXCMD interpretations see identical cycles.
module tb_probe;
 bit clk=0, clk270=0, resetn=0;
 always #20 clk=~clk;
 initial begin #10;clk270=1;forever #20 clk270=~clk270;end
 // The testbench data changes well before both sampling edges.
 reg dir=0,nxt=0;
 reg [7:0] din=0;
 reg [7:0] arm=1;
 reg [10:0] index=0;
 wire [31:0] q;
 wire [255:0] stats;
 ulpi_probe probe(.clk(clk),.clk270(clk270),.resetn(resetn),.enable(1'b1),
     .dir(dir),.nxt(nxt),.oe(1'b0),.stp(1'b0),.din(din),.arm(arm),
     .stats(stats),.sys(clk),.index(index),.q(q));
 wire [7:0] fixed_data=dir && !nxt && din[5:4]==2'b10 ? {din[7:6],2'b01,din[3:0]} : din;
 wire old_sop,new_sop;
 ulpi_rx baseline(.clk(clk),.rst_n(resetn),.listen(1'b1),.dir(dir),.nxt(nxt),.din(din),.sop(old_sop));
 ulpi_rx variant(.clk(clk),.rst_n(resetn),.listen(1'b1),.dir(dir),.nxt(nxt),.din(fixed_data),.sop(new_sop));
 integer starts=0,corrected=0;
 always @(posedge clk) begin
   starts<=starts+old_sop;
   corrected<=corrected+new_sop;
 end
 task send(input [9:0] pins);
  begin @(posedge clk); #1;{dir,nxt,din}=pins;end
 endtask
 initial begin
   repeat(4) @(negedge clk);resetn=1;
   repeat(2200) send(0);
   send('h200);send('h211);send('h369);send('h221);
   send('h392);send('h211);send('h3f8);send('h201);send(0);
   send('h200);send('h3f9);send('h201);send(0);
   send('h200);send('h35a);send('h201);send(0);
   repeat(521) send(0);
   if(starts!=4 || corrected!=3) $fatal(1,"RXCMD split");
   if(!stats[23] || stats[31:24]!=arm || stats[63:32]!=1 ||
      stats[95:64]!=1 || stats[127:96]!=1 || stats[159:128]!=0 ||
      stats[191:160]!=3 || stats[255:224]!=1) $fatal(1,"stats %h",stats);
   index=stats[21:11];repeat(3) @(posedge clk);
   if(!q[27] || q[9:0]!='h3f9 || q[19:10]!='h3f9) $fatal(1,"trigger record %h",q);
   #1;arm=2;repeat(5) send(0);
   if(stats[23] || stats[63:32]) $fatal(1,"rearm failed %h",stats);
   send('h200);send('h35a);send('h201);send(0);
   send('h200);send('h35a);send('h201);send(0);
   repeat(522) send(0);
   if(!stats[23] || stats[255:224]!=2) $fatal(1,"orphan trigger");
   $display("PASS raw pins, RXCMD split, frozen trigger and rearm");$finish;
 end
endmodule
