// Coherent level snapshots for low-rate controls and diagnostic counters.
// Not a pulse synchronizer: producer keeps a command until its effect is
// acknowledged. Intermediate status samples may be coalesced.
// The XPM holds the bus constant until the destination has latched it.
module cdc_snapshot #(parameter WIDTH=1) (
 input wire src_clk,dst_clk,
 input wire [WIDTH-1:0] src,
 output wire [WIDTH-1:0] dst
);
 reg send=0;
 wire received;
 always @(posedge src_clk) begin
   if(received) send<=0;
   else if(!send) send<=1;
 end
 xpm_cdc_handshake #(.WIDTH(WIDTH),.DEST_EXT_HSK(0),
   .DEST_SYNC_FF(3),.SRC_SYNC_FF(3),.INIT_SYNC_FF(1)) snapshot(
   .src_clk(src_clk),.src_in(src),.src_send(send),.src_rcv(received),
   .dest_clk(dst_clk),.dest_out(dst),.dest_req(),.dest_ack(1'b0));
endmodule
