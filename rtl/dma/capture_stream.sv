// Single-consumer record stream in clk domain. The word is stable until
// valid && ready during normal operation. Abort a run on source_failed.
// Consume the terminal word before switching sessions.
module capture_stream (
 input wire clk,resetn,pclk,release_n,phy_fs,listen,dir,nxt,input wire [7:0] din,
 input wire [1:0] line_state,output wire probe,input wire bus_pop,
 output wire [31:0] wake_trace,
 output wire bus_valid,bus_loss,output wire [127:0] bus_item,
 input wire [2:0] command,
 input wire [524:0] cfg,
 input wire [1535:0] watch_cfg, input wire [31:0] generation,
 input wire external_pin,output wire pulse,pulse_enable,
 output wire [31:0] applied,acknowledged,output wire [511:0] watch_status,
 output wire [31:0] dropped, output wire [63:0] observed,filtered,
 output wire running,source_ready,filter_selected,source_failed,
 output wire [63:0] out_data,output wire out_valid,input wire out_ready
);
 wire [2:0] c2;
 wire [524:0] settings;
 reg [524:0] frozen;
 wire [162:0] s2;
 cdc_snapshot #(.WIDTH(528)) command_cdc(.src_clk(clk),.dst_clk(pclk),
     .src({cfg,command}),.dst({settings,c2}));
 wire full,empty,push,pop,active,wr_busy,rd_busy,alive;
 wire [63:0] word,head,encoded,kept,seen,folded;
 wire [31:0] losses,oversize;
 wire capture_push,slot_full,gate_push,draining;
 wire ready=release_n && !wr_busy;
 reg filter_mode,fs;
 // PHY status and this latch are both in pclk. Configuration remains
 // immutable for the run, including any queued descriptors during drain.
 always @(posedge pclk)
   if(!ready) fs<=0;
   else if(!active && !draining) fs<=phy_fs && !c2[1];
 wire crc_ok;
 wire [111:0] payload_end;
 wire [3:0] payload_hits;
 // Change path only with the source stopped and the old terminal delivered.
 always @(posedge pclk) begin
   if(!ready) filter_mode<=0;
   else if(!active && !draining && !c2[0]) filter_mode<=c2[2];
   // The coherent RUN snapshot carries the entire bank. No mid-run edits.
   if(!active && !draining) frozen<=settings;
 end
 // Counters are final snapshots only. Read after DONE, never while active.
 wire [31:0] total_loss=losses+(filter_mode ? oversize : 32'b0);
 cdc_snapshot #(.WIDTH(163)) status_cdc(.src_clk(pclk),.dst_clk(clk),
     .src({seen,filter_mode ? folded : 64'b0,total_loss,filter_mode,ready,active || draining}),
     .dst(s2));
 assign observed=s2[162:99];
 assign filtered=s2[98:35];
 assign dropped=s2[34:3];
 assign running=s2[0];
 assign filter_selected=s2[2];
 assign source_ready=s2[1] && alive;
 source_guard guard(.clk(clk),.resetn(resetn),.pclk(pclk),.release_n(release_n),
     .watch(command[0] || running),.alive(alive),.failed(source_failed));
 assign out_data=head;
 assign out_valid=!empty && !rd_busy;
 assign pop=out_valid && out_ready;
 // Two coherent halves with the same generation. The writer may only
 // start modifying the shadow after the destination echoes the generation.
 wire [799:0] lo,hi;
 cdc_snapshot #(.WIDTH(800)) watch_lo(.src_clk(clk),.dst_clk(pclk),
    .src({generation,watch_cfg[767:0]}),.dst(lo));
 cdc_snapshot #(.WIDTH(800)) watch_hi(.src_clk(clk),.dst_clk(pclk),
    .src({generation,watch_cfg[1535:768]}),.dst(hi));
 wire [1535:0] program_words;
 wire [31:0] epoch,ack;
 wire safe_boundary,stop_due,data_trigger;
 wire [47:0] data_stamp,ticks;
 wire [511:0] summary;
 wire valid,sop,eop,rx_error,aborted,cmd;
 wire [7:0] data;
 reg halted;
 reg [31:0] lost_prev;
 watch_commit commit(.clk(pclk),.ready(ready),.active(active && filter_mode),
   .running(c2[0] && !halted),.safe_boundary(safe_boundary),.locked(summary[448]),
   .lo(lo),.hi(hi),.program_words(program_words),.epoch(epoch),.ack(ack));
 always @(posedge pclk) begin
   lost_prev<=losses;
   if(!ready || !c2[0]) halted<=0;
   else if(stop_due) halted<=1;
 end
 cdc_snapshot #(.WIDTH(576)) watch_return(.src_clk(pclk),.dst_clk(clk),
    .src({ack,epoch,summary}),.dst({acknowledged,applied,watch_status}));
 wire [2:0] bus_hit,bus_hint;
 wire asleep;
 wire bus_push;
 wire [31:0] wake_samples;
 cdc_snapshot #(.WIDTH(32)) wake_cdc(.src_clk(pclk),.dst_clk(clk),
     .src(wake_samples),.dst(wake_trace));
 wire [127:0] bus_record;
 bus_monitor observer(.clk(pclk),.resetn(ready),.active(active && !c2[1]),.fs(fs),
   .sop(sop),.eop(eop),.ticks(ticks),.line_state(line_state),
   .phy_ready(listen),.phy_fs(phy_fs),.probe(probe),
   .hit(bus_hit),.bus_hint(bus_hint),.asleep(asleep),.aborted(aborted),.wake_samples(wake_samples),.push(bus_push),.item(bus_record));
 bus_queue sideband(.pclk(pclk),.release_n(release_n),.clk(clk),.active(active),
   .push(bus_push),.pop(bus_pop),.item(bus_record),
   .valid(bus_valid),.loss(bus_loss),.head(bus_item));
 watch_engine monitor(.bus_hit(bus_hit),.bus_hint(bus_hint),.asleep(asleep),.fs(fs),.clk(pclk),.resetn(ready),.active(active && filter_mode),
   .valid(valid),.sop(sop),.eop(eop),.rx_error(rx_error),.aborted(aborted),
   .crc_ok(crc_ok),.data(data),.ticks(ticks),.observed(seen),
   .discontinuity(losses!=lost_prev),.external_pin(external_pin),
   .program_words(program_words),.generation(epoch),.data_trigger(data_trigger),
   .data_stamp(data_stamp),.safe_boundary(safe_boundary),.stop_due(stop_due),
   .pulse(pulse),.pulse_enable(pulse_enable),.summary(summary));
 stream_encoder ingress(.clk(pclk),.resetn(ready),
   .rules(frozen[522:11]),.payload_hits(payload_hits),
   .ticks(ticks),.valid(valid),.sop(sop),.eop(eop),.rx_error(rx_error),.aborted(aborted),.cmd(cmd),.data(data),
   .run(c2[0] && !halted && !stop_due),.test_mode(c2[1]),.listen(listen && !probe && phy_fs==fs),.dir(dir),.nxt(nxt),.din(din),
   .crc_ok(crc_ok),.payload_end(payload_end),
   .full(filter_mode ? slot_full : full),.push(capture_push),.word(encoded),
   .active(active),.dropped(losses),.observed(seen));
 filter_commit gate(.fs(fs),.data_trigger(data_trigger),.data_stamp(data_stamp),.payload_hits(payload_hits),.clk(pclk),.resetn(ready),.active(active && filter_mode),
   .cfg(frozen),.crc_ok(crc_ok),.payload_end(payload_end),
   .in_push(capture_push && filter_mode),.in_word(encoded),.in_full(slot_full),
   .full(full),.push(gate_push),.word(kept),.busy(draining),.filtered(folded),
   .oversize(oversize));
 assign word=filter_mode ? kept : encoded;
 assign push=filter_mode ? gate_push : capture_push;
 xpm_fifo_async #(.FIFO_MEMORY_TYPE("block"),.FIFO_WRITE_DEPTH(4096),
  .READ_DATA_WIDTH(64),.WRITE_DATA_WIDTH(64),.READ_MODE("fwft"),
  .FIFO_READ_LATENCY(0),.CDC_SYNC_STAGES(3),.USE_ADV_FEATURES("0000")) fifo(
   .rst(!release_n),.sleep(1'b0),.wr_clk(pclk),.rd_clk(clk),
   .wr_en(push && !wr_busy),.din(word),.full(full),.wr_rst_busy(wr_busy),
   .rd_en(pop),.dout(head),.empty(empty),.rd_rst_busy(rd_busy),
   .injectsbiterr(1'b0),.injectdbiterr(1'b0));
endmodule
