// Test receiver as seen by the existing byte frontend, and exercise the
// actual register controller against a USB3300 with a level-sensitive DIR.
module tb_fs_serial;
 reg clk=0, resetn=0, enable=0, dp=1, se0=0;
 always #5 clk=!clk;
 wire dir,nxt,valid,sop,eop,rx_error,aborted,cmd_valid;
 wire [7:0] din,data;
 fs_serial_rx tap(clk,resetn,enable,dp,se0,dir,nxt,din,);
 ulpi_rx rx(.clk(clk),.rst_n(resetn),.listen(enable),.*);
 integer log_file,stim,n,c;
 always @(posedge clk) begin
   if(valid) $fwrite(log_file,"%02x",data);
   if(eop) $fwrite(log_file," %d\n",rx_error);
 end
 reg [4:0] ctrl=0;
 reg serial=0,phy_dir=0,phy_nxt=0;
 reg [7:0] q=0;
 wire [7:0] od;
 wire stp,oe,hold,selected;
 wire [31:0] status;
 reg probe=0;
 wire [1:0] sensed;
 monitor_diag conf(.probe(probe),.sensed(sensed),.pclk(clk),.resetn(resetn),.dir(phy_dir),.nxt(phy_nxt),
   .din(q),.dout(od),.stp(stp),.oe(oe),.control(ctrl),.serial_request(serial),
   .serial_hold(hold),.serial_active(selected),.status(status));
 reg [7:0] mem[0:63];
 integer state=0,addr;
 always @(negedge clk) if(resetn) begin
    if(oe && phy_dir) $fatal(1,"ULPI contention");
    if(hold && (oe || od!=0)) $fatal(1,"serial output drive");
    case(state)
      0: if(oe && od[7]) begin
        phy_nxt=1; addr=od[5:0]; state=od[6] ? 1:3;
      end
      1: begin phy_nxt=0; phy_dir=1; state=2; end
      2: begin q=mem[addr]; state=5; end
      3: begin
        if(addr==10 && od!=0) $fatal(1,"OTG drive");
        if(addr==4 && od[4:3]!=1) $fatal(1,"OpMode");
        if(addr==7 && od==10 && mem[7]!=8) $fatal(1,"clock disabled");
        mem[addr]=od; state=4;
      end
      4: begin
        if(!stp) $fatal(1,"missing STP");
        phy_nxt=0;
        if(mem[7]==10) begin phy_dir=1; state=6; end else state=0;
      end
      5: begin phy_dir=0; state=0; end
      6: begin
        if(!hold) $fatal(1,"TX enable not held low");
        if(stp) begin mem[7]=8; phy_dir=0; state=0; end
      end
    endcase
 end
 initial begin
   #5000000; $fatal(1,"timeout");
 end
 initial begin
   for(n=0;n<64;n=n+1) mem[n]=0;
   mem[0]=8'h24; mem[1]=4; mem[2]=4;
   log_file=$fopen("serial.out","w");
   stim=$fopen("serial.in","r");
   repeat(4) @(negedge clk);
   resetn=1;
   wait(status==32'h00488801);
   probe=1; mem[21]=1;
   wait(status==32'h00498891);
   @(negedge clk);
   if(hold || selected || sensed!==1) $fatal(1,"unsafe HS probe %h %h %h",hold,selected,sensed);
   probe=0;
   wait(status==32'h00488801);
   serial=1;
   repeat(5) @(negedge clk);
   ctrl=1;
   wait(status==32'h00498811 && selected);
   if(!hold || mem[7]!=10) $fatal(1,"serial not ready");
   enable=1;
   while($fscanf(stim,"%d %d",c,n)==2) begin
     dp=c[0]; se0=c[1]; repeat(n) @(negedge clk);
   end
   repeat(50) @(negedge clk);
   enable=0; ctrl=0;
   wait(status==32'h00488801);
   if(hold || selected || mem[7]!=0) $fatal(1,"HS not restored");
   serial=0;
   repeat(5) @(negedge clk);
   ctrl=1;
   wait(status==32'h00498811);
   if(hold || selected) $fatal(1,"ULPI byte mode not restored");
   $fclose(log_file);
   $display("FSM PASS"); $finish;
 end
endmodule
