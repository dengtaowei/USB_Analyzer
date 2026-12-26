// Trigger plane. Independent of packet retention and downstream backpressure.
// Four programmable states. Configuration changes are applied between packets.
module watch_engine(
 input wire clk,resetn,active,fs,valid,sop,eop,rx_error,aborted,asleep,crc_ok,
 input wire [2:0] bus_hit,bus_hint,
 input wire [7:0] data, input wire [47:0] ticks, input wire [63:0] observed,
 input wire discontinuity,external_pin, input wire [1535:0] program_words,
 input wire [31:0] generation, input wire data_trigger, input wire [47:0] data_stamp,
 output wire safe_boundary, output wire stop_due,pulse,pulse_enable,
 output wire [511:0] summary
);
 import uba_contract::*;
 wire [31:0] raw_flags;
 wire [47:0] stamp;
 wire [63:0] seq;
 wire [7:0] pid;
 wire [10:0] length,endpoint;
 wire [2:0] direction;
 wire packet_open;
 reg [31:0] applied;
 wire changed=generation!=applied;
 wire clear=!active || !resetn || changed;
 watch_events source(.resetn(resetn && active),.restart(changed),.flags(raw_flags),.in_packet(packet_open),.*);
 wire [31:0] options=program_words[1471:1440];
 wire [31:0] width=program_words[1503:1472];
 wire [47:0] post={program_words[1519:1504],program_words[1439:1408]};
 (* ASYNC_REG="TRUE" *) reg [2:0] sync_pin;
 always @(posedge clk) sync_pin<={sync_pin[1:0],external_pin};
 wire edge_seen=options[0] && sync_pin[1]!=sync_pin[2] && sync_pin[2]==options[1];
 reg ext_pending;
 wire external_event=(edge_seen || ext_pending) && raw_flags==0;
 wire toggle_fault,retry;
 wire advance;
 wire [1:0] dest;
 wire [31:0] flags=raw_flags | (external_event ? (32'd1<<UBA_EV_GPIO) : 0) |
                   (toggle_fault ? (32'd1<<UBA_EV_TOGGLE) : 0) | (retry ? (32'd1<<UBA_EV_RETRY) : 0);
 reg [1:0] state;
 wire [351:0] slot=program_words[state*352+:352];
 wire [4:0] code=slot[4:0];
 wire [15:0] target=slot[47:32];
 wire [31:0] lower=slot[127:96], upper=slot[159:128],wait_limit=slot[191:160];
 wire [3:0] match,scope;
 reg [15:0] streak;
 reg [31:0] hits[0:3];
 reg [47:0] reference,previous;
 reg have_previous;
 reg fired,marked;
 reg [31:0] trigger_cause,mark_cause;
 reg [47:0] trigger_tick,mark_tick;
 reg [63:0] trigger_seq,mark_seq;
 reg [31:0] pulse_left;
 reg data_fired;
 reg [47:0] start_post,applied_tick;
 // Toggle tracking is opt-in for a known bulk/interrupt pipe. Track only
 // ACKed DATA0/1. No inference across a reset, discontinuity or lost context.
 reg tracked,expect_one,waiting,last_one;
 reg [13:0] pipe_key;
 wire [13:0] bus_key={direction,endpoint};
 wire bulk=slot[15] && slot[20] && direction!=0 && slot[23:21]==direction &&
           slot[19:16]==endpoint[10:7] && slot[14:8]==endpoint[6:0];
 wire binary_data=raw_flags[UBA_EV_DATA] && (pid==8'hc3 || pid==8'h4b) && bulk;
 assign toggle_fault=tracked && binary_data && bus_key==pipe_key && pid[3]!=expect_one;
 assign retry=waiting && binary_data && bus_key==pipe_key && pid[3]==last_one;
 wire context_lost=raw_flags[UBA_EV_BUS_IDLE] || raw_flags[UBA_EV_SE0_LONG] ||
                   raw_flags[UBA_EV_RESET] || raw_flags[UBA_EV_SUSPEND];
 always @(posedge clk) begin
   if(clear || discontinuity || raw_flags[UBA_EV_ERROR] || context_lost ||
      raw_flags[UBA_EV_SETUP] || raw_flags[UBA_EV_STALL] || (advance && dest!=state)) begin
     tracked<=0; waiting<=0;
   end else if(binary_data) begin
     pipe_key<=bus_key; last_one<=pid[3]; waiting<=1;
   end else if((raw_flags[UBA_EV_ACK] || raw_flags[UBA_EV_NYET]) && waiting && bulk && bus_key==pipe_key) begin
     tracked<=1; expect_one<=!last_one; waiting<=0;
   end
 end
 genvar i;
 for(i=0;i<4;i=i+1) begin: compare
   watch_step step(.clk(clk),.valid(valid),.sop(sop),.data(data),.flags(flags),
      .cfg(program_words[i*352+:352]),.endpoint(endpoint),.length(length),
      .direction(direction),.pid(pid),.qualifies(match[i]),.scope(scope[i]));
 end
 wire [47:0] interval=stamp-previous;
 wire range_ok=(lower==0 && upper==0) || (have_previous && interval>=lower &&
                                          (upper==0 || interval<=upper));
 wire sample=match[state];
 wire hit=sample && range_ok && code!=UBA_EV_SILENCE;
 wire won=hit && streak>=target-1'b1;
 // Delay the deadline while a packet is open. Compare its actual start with
 // the deadline before accepting a late response. Equality favors the event.
 wire [47:0] elapsed=(raw_flags[UBA_EV_PACKET] ? stamp : ticks)-reference;
 wire expired=wait_limit!=0 && !asleep && !raw_flags[UBA_EV_BUS_IDLE] &&
      ((raw_flags[UBA_EV_PACKET] && elapsed>wait_limit) ||
       (!packet_open && !sop && !raw_flags[UBA_EV_PACKET] && elapsed>=wait_limit && !sample));
 assign advance=expired || won;
 assign dest=expired ? slot[51:50] : slot[49:48];
 wire [2:0] action=expired ? slot[54:52] : slot[7:5];
 wire [47:0] fire_tick=expired ? reference+wait_limit : stamp;
 wire [63:0] related_seq=expired || !raw_flags[UBA_EV_PACKET] ? 0 : seq;
 wire [31:0] cause={16'd0,5'd0,expired,state,3'd0,code};
 wire [47:0] post_elapsed=ticks-start_post;
 assign stop_due=active && ticks!=0 && (fired || data_fired) && options[4] && post_elapsed>=post;
 assign pulse_enable=options[2] && active;
 assign pulse=(pulse_left!=0)^options[3];
 // Both trigger paths freeze updates. Never swap on the trigger edge.
 wire locked=fired || data_fired;
 wire triggering=data_trigger || (advance && action[1] && code!=0 && !discontinuity);
 assign safe_boundary=!packet_open && !sop && !eop && raw_flags==0 && !locked && !triggering;
 // 16 little-endian MMIO words. Snapshot is read after the terminal word.
 assign summary={applied_tick,15'd0,locked,hits[3],hits[2],hits[1],hits[0],
                 mark_seq,16'd0,mark_tick,mark_cause,
                 trigger_seq,16'd0,trigger_tick,trigger_cause};
 integer k;
 always @(posedge clk) begin
   if(!resetn) begin
     applied<=0; applied_tick<=0;
     pulse_left<=0; fired<=0; marked<=0; data_fired<=0; ext_pending<=0;
     trigger_cause<=0; mark_cause<=0;
   end else begin
     applied<=generation;
     if(changed) applied_tick<=active ? ticks : 0;
     if(clear || ticks==0) begin
       reference<=active ? ticks : 0; state<=0; streak<=0; have_previous<=0;
       ext_pending<=0; pulse_left<=0;
       if(active || changed) begin
         trigger_cause<=0; mark_cause<=0;
         trigger_tick<=0; trigger_seq<=0; mark_tick<=0; mark_seq<=0;
         // The retention plane is not restarted by an EDIT. Its D9 can
         // retire on this very edge, after the bank switch was accepted.
         fired<=0; marked<=0;
         data_fired<=active && ticks!=0 && data_trigger;
         if(data_trigger) start_post<=data_stamp;
         for(k=0;k<4;k=k+1) hits[k]<=0;
       end
     end else begin
       if(edge_seen) ext_pending<=1;
       if(external_event) ext_pending<=0;
       if(pulse_left!=0) pulse_left<=pulse_left-1'b1;
       if(data_trigger && !data_fired && !fired) begin
         start_post<=data_stamp; data_fired<=1;
       end
       // Bus transitions invalidate transaction context, never the program.
       // Freeze the deadline during silence. Interval tests retain wall time.
       if(discontinuity) begin
         state<=0; reference<=ticks; streak<=0; have_previous<=0;
       end else begin
         if(asleep) reference<=reference+1'b1;
         if(context_lost && slot[29]) streak<=0;
       end
       if(!discontinuity && code!=0) begin
         if(sample && !expired) begin
           previous<=stamp; have_previous<=1;
           if(code==UBA_EV_SILENCE) reference<=stamp;
           if(!(&hits[state])) hits[state]<=hits[state]+1'b1;
         end
         if(hit) streak<=streak+1'b1;
         else if(slot[29] && scope[state]) streak<=0;
         if(advance) begin
           reference<=fire_tick; state<=dest; streak<=0;
           if(dest!=state || expired) have_previous<=0;
           if(action[0] && !marked) begin
             mark_cause<=cause; mark_tick<=fire_tick; mark_seq<=related_seq; marked<=1;
           end
           if(action[1] && !fired && !data_fired) begin
             trigger_cause<=cause; trigger_tick<=fire_tick; trigger_seq<=related_seq;
             fired<=1; start_post<=fire_tick;
           end
           if(action[2] && options[2]) pulse_left<=width;
         end
       end
     end
   end
 end
endmodule
