// Exercise the extension port without ULPI, USB3300 or PS. A run may
// end during a packet. Stop must wait for EOP and for terminal acceptance.
module tb_ports;
 bit clk=0,pclk=0,enable_clk=1,resetn=0,watch=0,release_n=0;
 always #5 clk=!clk;
 always #8 if(enable_clk) pclk=!pclk;
 wire alive,failed;
 source_guard #(.LOG_TIMEOUT(8)) guard(.*);
 bit run=0,listen=1,idle_bus=1,valid=0,sop=0,eop=0,rx_error=0,aborted=0,full=0;
 bit [7:0] data;
 wire push,active,accept;
 wire [63:0] word,observed;
 wire [31:0] dropped;
 wire [47:0] ticks;
 packet_encoder enc(.*);
 integer n=0;
 always @(posedge clk) if(push) begin
   case(n)
     0: if(word[63:56]!=8'h80 || word[7:0]!=8'hc3) $fatal(1,"header");
     1: if(word!=64'h4a00000000005a33) $fatal(1,"tail");
     2: if(word!=64'hff00000000000000) $fatal(1,"end");
     default: $fatal(1,"extra word");
   endcase
   n=n+1;
 end
 initial begin
   repeat(5) @(negedge clk);
   resetn=1;release_n=1;
   wait(alive);
   @(negedge clk);run=1;watch=1;
   wait(accept);
   @(negedge clk); idle_bus=0;valid=1;sop=1;data=8'hc3;
   @(negedge clk); sop=0;data=8'h33;run=0;
   @(negedge clk); if(!accept) $fatal(1,"premature stop");data=8'h5a;
   @(negedge clk); valid=0;eop=1;rx_error=1;
   @(negedge clk); eop=0;full=1;
   repeat(16) @(negedge clk);
   if(n!=2 || !active || observed!=1 || dropped) $fatal(1,"backpressure");
   full=0;
   repeat(3) @(negedge clk);
   if(n!=3 || active || failed) $fatal(1,"terminal");
   enable_clk=0;
   repeat(300) @(negedge clk);
   if(!failed || alive) $fatal(1,"stopped pclk");
   enable_clk=1;watch=0;
   repeat(100) @(negedge clk);
   if(!failed || alive) $fatal(1,"lost sticky fault");
   resetn=0;repeat(3) @(negedge clk);resetn=1;wait(alive);
   @(negedge clk);watch=1;release_n=0;
   repeat(8) @(negedge clk);
   if(!failed || alive) $fatal(1,"lost lock");
   $display("PORTS PASS"); $finish;
 end
 initial #50000 $fatal(1,"timeout");
endmodule
