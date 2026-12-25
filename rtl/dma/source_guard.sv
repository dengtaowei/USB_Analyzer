// A stopped capture clock cannot report its own failure. Keep a fault
// until global reset: a partial DDR page and a reset async FIFO must
// never be reused as a new valid run.
module source_guard #(parameter LOG_TIMEOUT=10) (
 input wire clk,resetn,pclk,release_n,watch,
 output wire alive,output reg failed
);
 reg [5:0] divider=0;
 always @(posedge pclk) divider<=divider+1'b1;
 (* ASYNC_REG="TRUE" *) reg [1:0] lock_sync=0;
 (* ASYNC_REG="TRUE" *) reg [1:0] beat_sync=0;
 reg prev,qualified;
 reg [LOG_TIMEOUT-1:0] timer;
 assign alive=qualified && lock_sync[1] && !failed;
 always @(posedge clk) begin
   lock_sync<={lock_sync[0],release_n};
   beat_sync<={beat_sync[0],divider[5]};
   prev<=beat_sync[1];
   if(!resetn) begin
     failed<=0; qualified<=0; timer<=0;
   end else begin
     if(!lock_sync[1]) begin qualified<=0; timer<=0; end
     else if(beat_sync[1]!=prev) begin qualified<=1; timer<=0; end
     else if(&timer) qualified<=0;
     else timer<=timer+1'b1;
     if(watch && !alive) failed<=1;
   end
 end
endmodule
