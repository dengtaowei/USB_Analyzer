// Thresholds shortened to exercise off-by-one cases without a long simulation.
module tb_bus;
 bit aborted=0,clk=0,resetn=0,active=0,fs=1,sop=0,eop=0,phy_ready=1,phy_fs=1;
 reg [47:0] ticks=0;
 reg [1:0] line_state;
 wire probe,push,asleep;
 wire [2:0] bus_hint;
 wire [31:0] wake_samples;
 wire [2:0] hit;
 wire [127:0] item;
 always #5 clk=~clk;
 bus_monitor #(.LEVEL(5),.QUIET(16),.LONG_SE0(10),.REVERT(20),.SETTLE(3)) dut(.*);
 integer events=0,idles=0,wakes=0,zeros=0;
 always @(posedge clk) begin
   if(bus_hint[0]) idles=idles+1;
   if(bus_hint[1]) wakes=wakes+1;
   if(bus_hint[2]) zeros=zeros+1;
 end
 task sample(input [1:0] ls,input integer n);
   repeat(n) begin
     line_state=ls; @(negedge clk);
     if(push) events=events+1;
     if(fs && probe) $fatal(1,"FS switched");
     ticks=ticks+1;
   end
 endtask
 task check_item(input [7:0] kind,input [7:0] flags,input [47:0] a,b);
   if(push!==1 || item!=={16'd0,flags,kind,b[47:0],a[47:0]} ||
       hit!==(flags[0] ? (3'd1<<(kind-1)) : 3'd0))
     $fatal(1,"t=%d kind=%d flags=%d a=%d b=%d got %h %h hit=%h",ticks,kind,flags,a,b,push,item,hit);
 endtask
 task start_run(input bit speed);
   begin
     active=0; sample(0,4); ticks=0; events=0;
     fs=speed; phy_fs=speed; active=1;
   end
 endtask
 task packet;
   begin sop=1; sample(2,1); sop=0; eop=1; sample(0,1); eop=0; end
 endtask
 task inspect_hs(input [1:0] ls);
   begin
     start_run(0); packet(); sample(0,19);
     if(probe) $fatal(1,"early probe");
     sample(0,1); if(!probe) $fatal(1,"missing probe");
     phy_ready=0; sample(ls,2); phy_fs=1; phy_ready=1; sample(ls,3);
   end
 endtask
 initial begin
   sample(0,4); resetn=1;
   start_run(1); sample(0,28); sample(1,2); sample(0,4);
   if(events) $fatal(1,"unplugged/EOP");
   sample(0,1); check_item(1,17,30,35);
   sample(0,8); sample(1,1); check_item(1,16,30,43);
   packet(); sample(1,15);
   if(events!=2) $fatal(1,"early suspend");
   sample(1,1); check_item(2,1,46,62);
   sample(1,4); sample(2,1); check_item(2,0,46,66);
   sample(2,4); check_item(3,1,66,71);
   sample(2,8); sample(0,1); check_item(3,0,66,79);
   sample(0,2); sample(1,2);
   if(events!=6) $fatal(1,"resume EOP");
   start_run(1); sample(1,16); check_item(2,21,0,16);
   active=0; sample(1,1); check_item(2,22,0,16);
   start_run(0); sample(0,100);
   if(events || probe) $fatal(1,"cold HS");
   inspect_hs(1); check_item(2,9,2,27);
   sample(2,1); check_item(2,8,2,27);
   sample(2,4); check_item(3,9,27,32);
   sample(2,5); sample(0,1); check_item(3,8,27,37);
   if(probe) $fatal(1,"HS restore");
   phy_fs=0; sample(0,1); check_item(4,0,21,38);
   inspect_hs(0); check_item(1,25,2,27);
   phy_fs=0; sample(0,1); check_item(4,0,21,27);
   sample(0,4); sop=1; sample(0,1); sop=0; check_item(1,24,2,32);
   inspect_hs(1); active=0; sample(1,1); check_item(2,10,2,27);
   sample(1,1); check_item(4,2,21,27);
   inspect_hs(1); sample(0,5); check_item(1,25,27,32);
   start_run(1); packet(); sample(1,16);
   sample(0,1); sample(1,1); sample(2,5); check_item(3,1,20,25);
   sample(2,12);
   if(wake_samples!==32'haaaaaaa4) $fatal(1,"wake trace");
   sample(0,1); check_item(3,0,20,37);
   inspect_hs(1); sample(0,2); sample(2,5); check_item(3,9,29,34);
   start_run(1); idles=0; wakes=0; zeros=0;
   sample(0,32);
   if(idles || wakes || zeros) $fatal(1,"cold hints");
   packet(); sample(1,15);
   if(asleep || idles) $fatal(1,"early idle");
   sample(1,1);
   if(!asleep || idles!=1) $fatal(1,"missing idle");
   sample(0,9);
   if(zeros) $fatal(1,"early SE0");
   sample(0,15); packet();
   if(zeros!=1 || idles!=1 || wakes!=1 || asleep) $fatal(1,"hint count");
   start_run(0); packet(); sample(0,40);
   if(zeros!=1) $fatal(1,"HS squelch");
   $display("BUS PASS"); $finish;
 end
endmodule
