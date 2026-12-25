// Single-consumer record stream in clk domain. The word is stable until
// valid && ready during normal operation. Abort a run on source_failed.
// Consume the terminal word before switching sessions.
module capture_stream (
 input wire clk,resetn,pclk,release_n,listen,dir,nxt,input wire [7:0] din,
 input wire [2:0] command,
 output wire [31:0] dropped, output wire [63:0] observed,filtered,
 output wire running,source_ready,idle_selected,source_failed,
 output wire [63:0] out_data,output wire out_valid,input wire out_ready
);
 wire [2:0] c2;
 wire [162:0] s2;
 cdc_snapshot #(.WIDTH(3)) command_cdc(.src_clk(clk),.dst_clk(pclk),
     .src(command),.dst(c2));
 wire full,empty,push,pop,active,wr_busy,rd_busy,alive;
 wire [63:0] word,head,encoded,kept,seen,folded;
 wire [31:0] losses,oversize;
 wire capture_push,slot_full,gate_push,draining;
 reg idle_mode;
 wire ready=release_n && !wr_busy;
 // Change path only with the source stopped and the old terminal delivered.
 always @(posedge pclk) begin
   if(!ready) idle_mode<=0;
   else if(!active && !draining && !c2[0]) idle_mode<=c2[2];
 end
 // Counters are final snapshots only. Read after DONE, never while active.
 wire [31:0] total_loss=losses+(idle_mode ? oversize : 32'b0);
 cdc_snapshot #(.WIDTH(163)) status_cdc(.src_clk(pclk),.dst_clk(clk),
     .src({seen,idle_mode ? folded : 64'b0,total_loss,idle_mode,ready,active || draining}),
     .dst(s2));
 assign observed=s2[162:99];
 assign filtered=s2[98:35];
 assign dropped=s2[34:3];
 assign running=s2[0];
 assign idle_selected=s2[2];
 assign source_ready=s2[1] && alive;
 source_guard guard(.clk(clk),.resetn(resetn),.pclk(pclk),.release_n(release_n),
     .watch(command[0] || running),.alive(alive),.failed(source_failed));
 assign out_data=head;
 assign out_valid=!empty && !rd_busy;
 assign pop=out_valid && out_ready;
 stream_encoder ingress(.clk(pclk),.resetn(ready),
   .run(c2[0]),.test_mode(c2[1]),.listen(listen),.dir(dir),.nxt(nxt),.din(din),
   .full(idle_mode ? slot_full : full),.push(capture_push),.word(encoded),
   .active(active),.dropped(losses),.observed(seen));
 idle_commit gate(.clk(pclk),.resetn(ready),.active(active && idle_mode),
   .in_push(capture_push && idle_mode),.in_word(encoded),.in_full(slot_full),
   .full(full),.push(gate_push),.word(kept),.busy(draining),.filtered(folded),
   .oversize(oversize));
 assign word=idle_mode ? kept : encoded;
 assign push=idle_mode ? gate_push : capture_push;
 xpm_fifo_async #(.FIFO_MEMORY_TYPE("block"),.FIFO_WRITE_DEPTH(4096),
  .READ_DATA_WIDTH(64),.WRITE_DATA_WIDTH(64),.READ_MODE("fwft"),
  .FIFO_READ_LATENCY(0),.CDC_SYNC_STAGES(3),.USE_ADV_FEATURES("0000")) fifo(
   .rst(!release_n),.sleep(1'b0),.wr_clk(pclk),.rd_clk(clk),
   .wr_en(push && !wr_busy),.din(word),.full(full),.wr_rst_busy(wr_busy),
   .rd_en(pop),.dout(head),.empty(empty),.rd_rst_busy(rd_busy),
   .injectsbiterr(1'b0),.injectdbiterr(1'b0));
endmodule
