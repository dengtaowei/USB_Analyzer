// Independent event FIFO. PS reads all four words before explicitly popping.
// Full never throttles ULPI. Overflow is sticky until the next RUN.
module bus_queue(
 input wire pclk,release_n,clk,active,push,pop,input wire [127:0] item,
 output wire valid,loss,output wire [127:0] head
);
 wire full,empty,wb,rb;
 reg lost,prev;
 always @(posedge pclk) begin
   prev<=active;
   if(!release_n || (active && !prev)) lost<=0;
   else if(push && (full || wb)) lost<=1;
 end
 xpm_cdc_single #(.DEST_SYNC_FF(3),.SRC_INPUT_REG(0)) overflow(
   .src_clk(pclk),.dest_clk(clk),.src_in(lost),.dest_out(loss));
 assign valid=!empty && !rb;
 xpm_fifo_async #(.FIFO_MEMORY_TYPE("block"),.FIFO_WRITE_DEPTH(256),
   .READ_DATA_WIDTH(128),.WRITE_DATA_WIDTH(128),.READ_MODE("fwft"),
   .FIFO_READ_LATENCY(0),.CDC_SYNC_STAGES(3),.USE_ADV_FEATURES("0000")) events(
   .rst(!release_n),.sleep(1'b0),.wr_clk(pclk),.rd_clk(clk),
   .wr_en(push && !full && !wb),.din(item),.full(full),.wr_rst_busy(wb),
   .rd_en(pop && valid),.dout(head),.empty(empty),.rd_rst_busy(rb),
   .injectsbiterr(1'b0),.injectdbiterr(1'b0));
endmodule
