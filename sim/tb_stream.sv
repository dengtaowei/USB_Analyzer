// Replacement PL sink for the real XPM FIFO. Unrelated clocks, no PS7.
module tb_stream;
 bit clk=0,pclk=0,resetn=0,release_n=0,listen=1,dir=0,nxt=0;
 reg [7:0] din=0;
 reg [2:0] command=0;
 wire [31:0] dropped;
 wire [63:0] observed,filtered,out_data;
 wire running,source_ready,filter_selected,source_failed,out_valid;
 reg [15:0] random_bits=16'h39a3;
 wire out_ready=random_bits[0] && !random_bits[1];
 wire probe,bus_valid,bus_loss;
 wire [127:0] bus_item;
 wire [31:0] wake_trace;
 bit phy_fs=0,bus_pop=0;
 bit [1:0] line_state=0;
 capture_stream dut(.watch_cfg(1536'd0),.generation(32'd0),.external_pin(1'b0),
   .acknowledged(),.applied(),.watch_status(),.pulse(),.pulse_enable(),.cfg(523'd3),.*);
 always #5 clk=~clk;
 always #8 pclk=~pclk;
 task expect_bus(input [7:0] kind,flags,input integer duration);
   reg [127:0] first;
   begin
     wait(bus_valid);
     @(negedge clk); first=bus_item;
     repeat(4) @(negedge clk);
     if(!bus_valid || first!==bus_item || bus_loss || bus_item[111:96]!=={flags,kind})
       $fatal(1,"unstable bus FIFO %h",bus_item);
     if(duration && bus_item[95:48]-bus_item[47:0]!=duration)
       $fatal(1,"duration %d %h",duration,bus_item);
     bus_pop=1; @(negedge clk); bus_pop=0;
   end
 endtask
 integer packets=0,terminals=0,words=0;
 bit tail=0,stalled=0;
 reg [63:0] saved;
 always @(posedge clk) begin
   random_bits<={random_bits[14:0],random_bits[15]^random_bits[13]^random_bits[12]^random_bits[10]};
   if(stalled && (!out_valid || saved!==out_data)) $fatal(1,"unstable data");
   stalled<=out_valid && !out_ready;
   saved<=out_data;
   if(source_failed) $fatal(1,"false watchdog fault");
   if(out_valid && out_ready) begin
     words=words+1;
     if(out_data==64'hff00000000000000 && !tail) terminals=terminals+1;
     else if(out_data[63:56]==8'h80 && out_data[7:0]==8'hd2 && !tail) tail=1;
     else if(out_data==64'h4000000000000000 && tail) begin tail=0; packets=packets+1; end
     else $fatal(1,"bad word %h",out_data);
   end
 end
 initial begin
   repeat(15) @(negedge clk);resetn=1;
   repeat(10) @(negedge pclk);release_n=1;
   wait(source_ready);
   @(negedge clk);command=3;
   wait(running);repeat(2200) @(negedge pclk);
   command=2;wait(terminals==1 && !running);
   if(packets<7 || packets!=observed || dropped || filtered) $fatal(1,"test accounting");
   @(negedge clk);command=4;
   wait(filter_selected);command=5;
   wait(running);repeat(40) @(negedge pclk);
   packets=0;
   repeat(28) begin
     @(negedge pclk);dir=1;nxt=1;din=0;
     @(negedge pclk);din=8'hd2;
     @(negedge pclk);dir=0;nxt=0;
     repeat(6) @(negedge pclk);
   end
   @(negedge clk);command=4;
   wait(terminals==2 && !running);
   repeat(40) @(negedge clk);
   if(packets!=28 || observed!=28 || dropped || filtered) $fatal(1,"idle accounting");
   command=0;wait(!filter_selected);
   // Trigger HS reversion with a real packet. Ignore PHY register
   // replies while switching and drain event metadata asynchronously.
   @(negedge clk);command=1;wait(running);
   repeat(40) @(negedge pclk);
   dir=1;nxt=1;din=0;
   @(negedge pclk);din=8'hd2;
   @(negedge pclk);dir=0;nxt=0;
   wait(probe); @(negedge pclk);
   listen=0; dir=1; nxt=1; din=8'hca;
   repeat(80) @(negedge pclk);
   phy_fs=1; listen=1; dir=0; nxt=0; line_state=1;
   expect_bus(2,9,0);
   @(negedge pclk);line_state=0;
   @(negedge pclk);line_state=2;
   repeat(450) @(negedge pclk);line_state=0;
   wait(!probe);
   listen=0;repeat(30) @(negedge pclk);
   phy_fs=0;listen=1;
   expect_bus(2,8,0);expect_bus(3,9,150);expect_bus(3,8,450);expect_bus(4,0,0);
   @(negedge clk);command=0;
   wait(terminals==3 && !running);
   repeat(40) @(negedge clk);
   if(bus_valid || bus_loss || observed!=1 || dropped || wake_trace!==32'haaaaaaa8)
     $fatal(1,"HS probe accounting %h %h",observed,wake_trace);
   $display("STREAM PASS: %d words, coherent mode switch and alternate sink",words);
   $finish;
 end
 initial #5000000 $fatal(1,"timeout");
endmodule
