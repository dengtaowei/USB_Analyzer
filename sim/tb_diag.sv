module tb;
 bit clk=0,resetn=0,dir=0,nxt=0;
 bit [7:0] din;
 bit [4:0] ctrl=0;
 wire [7:0] dout;
 wire stp,oe,we;
 wire [31:0] status,id,act,count;
 wire [13:0] idx;
 wire [63:0] record_data;
 wire [191:0] diag;
 monitor_diag dut(clk,resetn,dir,nxt,din,dout,stp,oe,ctrl,1'b0,,,status,id,act,count,we,idx,record_data,diag,1'b0,);
 always #5 clk=!clk;
 always @(posedge clk) begin
   if(oe && dir) $fatal(1,"collision");
   if(status[0] && (stp || dout!=0)) $fatal(1,"not passive");
   if(we) $display("%d %x",idx,record_data);
 end
 task tick; begin @(negedge clk); end endtask
 task put(input bit d,input bit n,input [7:0] b);
 begin dir=d; nxt=n; din=b; tick(); end endtask
 task write_reg(input [7:0] addr,input [7:0] value);
 begin
   while(!oe || dout!=addr) tick();
   put(0,1,0);
   if(dout!==value) $fatal(1,"bad reg data");
   put(0,1,0);
   if(!stp || dout!=0) $fatal(1,"no stop");
   put(0,0,0);
 end endtask
 task read_reg(input [7:0] addr,input [7:0] value);
 begin
   while(!oe || dout!=addr) tick();
   put(0,1,0); put(1,0,0); put(1,0,value); put(0,0,0);
 end endtask
 task setup_phy(input [7:0] fc,input [7:0] otg);
 begin
  write_reg('h84,fc); write_reg('h8a,0);
  read_reg('hc4,fc); read_reg('hca,otg);
  read_reg('hc0,'h24);read_reg('hc1,4);read_reg('hc2,4);read_reg('hc3,0);
  read_reg('hc7,0); read_reg('hcd,'h1f); read_reg('hd0,'h1f);
  read_reg('hd3,'h12); read_reg('hd5,2);
  repeat(12) tick();
 end endtask
 initial begin
  repeat(4) tick(); resetn=1;
  setup_phy('h48,0);
  if(!status[0]) $fatal(1,"not ready");
  ctrl='h14; repeat(4) tick();
  put(1,1,0); put(1,1,'ha5); put(0,0,0);
  if(count!=0) $fatal(1,"triggered early");
  put(1,1,0); put(1,1,'h2d); put(1,0,'h1f); put(1,1,0);
  put(1,1,'h10); put(1,0,'h0f); put(0,0,0);
  put(1,0,0); put(1,0,'h1f); put(1,1,'hd2); put(1,0,'h3f); put(0,0,0);
  if(count!='h00020006) $fatal(1,"bad byte/packet count");
  if(diag[39:0]!=40'h02121f1f00 || diag[127:96]!=5 || diag[159:128]!=4)
    $fatal(1,"bad diagnostic values %h",diag);
  ctrl=8; repeat(6) tick();
  if(count!=0) $fatal(1,"not cleared");
  ctrl=1; setup_phy('h49,32);
  if(status[0]) $fatal(1,"bad OTG readback accepted");
  ctrl=11;
  write_reg('h84,'h69);write_reg('h87,0);write_reg('h8d,31);write_reg('h90,31);
  setup_phy('h49,0);
  if(!status[0]) $fatal(1,"restore failed");
  $display("PASS"); $finish;
 end
 initial #900000 $fatal(1,"timeout");
endmodule
