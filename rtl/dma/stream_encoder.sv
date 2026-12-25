// Board-facing ULPI adapter. Other sources instantiate packet_encoder directly.
module stream_encoder #(parameter FLUSH_BITS=19) (
 input wire clk, resetn, run, test_mode, listen, dir, nxt,
 input wire [7:0] din, input wire full,
 output wire push, output wire [63:0] word,
 output wire active, output wire [31:0] dropped, output wire [63:0] observed
);
 wire [47:0] ticks;
 wire accept;
 wire valid,sop,eop,rx_error,aborted;
 wire [7:0] data;
 // Test mode never drives the physical bus. One ACK every 256 cycles.
 wire direction = test_mode ? (ticks[7:1]==0) : dir;
 ulpi_rx rx(.clk(clk),.rst_n(resetn),.listen(accept),
   .dir(direction),.nxt(test_mode ? 1'b1 : nxt),.din(test_mode ? 8'hd2 : din),
   .valid(valid),.sop(sop),.eop(eop),.rx_error(rx_error),.aborted(aborted),
   .data(data),.cmd_valid());

 packet_encoder #(.FLUSH_BITS(FLUSH_BITS)) packets(
   .clk(clk),.resetn(resetn),.run(run),.listen(test_mode || listen),
   .idle_bus(!direction),.accept(accept),.ticks(ticks),
   .valid(valid),.sop(sop),.eop(eop),.rx_error(rx_error),.aborted(aborted),.data(data),
   .full(full),.push(push),.word(word),.active(active),.dropped(dropped),.observed(observed));
endmodule
