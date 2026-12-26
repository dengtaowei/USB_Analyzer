// An acknowledged request can be rejected. Never stall DMA on a locked trigger.
// The two shadow halves remain stable until the PS sees the matching reply.
module watch_commit (
 input wire clk,ready,active,running,safe_boundary,locked,
 input wire [799:0] lo,hi,
 output reg [1535:0] program_words,
 output reg [31:0] epoch,ack
);
 import uba_contract::*;
 wire [31:0] request=lo[799:768];
 wire edit=hi[1440-768+UBA_EDIT_BIT];
 wire reject=edit && (!active || !running || locked);
 wire accept=edit ? (active && running && safe_boundary) : !active;
 reg [31:0] handled;
 always @(posedge clk) begin
   if(!ready) begin
     handled<=0; ack<=0; epoch<=0; program_words<=0;
   end else begin
     // Delay the acknowledgment until watch_engine has latched applied_tick.
     ack<=handled;
     if(request==hi[799:768] && request!=handled && (accept || reject)) begin
       handled<=request;
       if(!reject) begin
         epoch<=request;
         program_words<={hi[767:0],lo[767:0]};
       end
     end
   end
 end
endmodule
