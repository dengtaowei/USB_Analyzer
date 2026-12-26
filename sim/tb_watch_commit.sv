// Drive the real trigger engine and epoch arbiter together. No PS or USB pins.
module tb_watch_commit;
 import uba_contract::*;
 bit clk=0, resetn=0, active=0, valid=0, sop=0, eop=0, rx_error=0, aborted=0, cmd=0, crc_ok=1;
 bit [7:0] data=0;
 bit [47:0] ticks=0, data_stamp=0;
 bit [63:0] observed=0;
 bit discontinuity=0,external_pin=0,data_trigger=0;
 bit [799:0] lo=0,hi=0;
 wire [1535:0] program_words;
 wire [31:0] generation,ack;
 wire safe_boundary,stop_due,pulse,pulse_enable;
 wire [511:0] summary;
 always #5 clk=~clk;
 always @(posedge clk) ticks<=active?ticks+1:0;
 watch_commit arbiter(.ready(resetn),.running(active),.locked(summary[448]),.epoch(generation),.*);
 watch_engine dut(.bus_hit(3'd0),.bus_hint(3'd0),.asleep(1'b0),.fs(1'b0),.*);
 task automatic request(input [31:0] id,input bit edit);
   lo[799:768]=id; hi[799:768]=id;
   hi[1440-768+UBA_EDIT_BIT]=edit;
 endtask
 task automatic verify(input [31:0] id,input [31:0] effective);
   repeat(5) @(negedge clk);
   if(ack!==id || generation!==effective) $fatal(1,"bad reply %d %d",ack,generation);
 endtask
 initial begin
   repeat(4) @(negedge clk);resetn=1;
   request(1,0);verify(1,1);
   active=1;repeat(5) @(negedge clk);
   request(2,1);hi[799:768]=1;verify(1,1); // unequal halves cannot commit
   request(2,1);verify(2,2);
   if(!summary[511:464])$fatal(1,"missing application timestamp");
   request(3,1);data_trigger=1;data_stamp=ticks;
   @(negedge clk);data_trigger=0;
   verify(3,2);
   if(!summary[448] || summary[31:0] || stop_due)$fatal(1,"D9 lock lost");
   request(4,1);verify(4,2);
   active=0;request(5,1);verify(5,2);
   lo[31:0]=UBA_EV_ACK|64;lo[63:32]=1;lo[95:64]=1024<<11;
   request(6,0);verify(6,6);
   active=1;repeat(6) @(negedge clk);
   data=8'hd2;valid=1;sop=1;
   @(negedge clk);eop=1;valid=0;sop=0;observed=1;
   @(negedge clk);eop=0;request(7,1);
   verify(7,6);
   if(!summary[448] || summary[31:0]!=UBA_EV_ACK)$fatal(1,"event lock lost");
   active=0;lo[31:0]=0;request(8,0);verify(8,8);
   active=1;repeat(6) @(negedge clk);
   request(9,1);
   // A D9 from the retention pipeline can arrive one edge after acceptance,
   // while the watch program is clearing its old context.
   @(negedge clk);data_trigger=1;data_stamp=ticks;
   @(negedge clk);data_trigger=0;
   verify(9,9);
   if(!summary[448])$fatal(1,"D9 lost on epoch restart");
   request(10,1);verify(10,9);
   $display("WATCH COMMIT PASS");$finish;
 end
endmodule
