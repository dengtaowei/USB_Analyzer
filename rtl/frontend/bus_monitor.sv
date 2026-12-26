// Passive bus observer. Times are half-open intervals in the packet clock.
// Keep the hardware trigger at qualification, backdate the record to the edge.
// A capture starting in SE0 is indistinguishable from an unplugged port.
module bus_monitor #(
 parameter integer LEVEL=150, QUIET=180000, REVERT=195000, SETTLE=600, LONG_SE0=600000
)(
 input wire clk,resetn,active,fs,sop,eop,aborted,
 input wire [47:0] ticks,
 input wire [1:0] line_state,
 input wire phy_ready,phy_fs,
 output reg probe,asleep, output wire [2:0] bus_hint,
 output reg [2:0] hit,output reg [31:0] wake_samples,
 output reg push,output reg [127:0] item
);
 localparam [1:0] ZERO=0,J=1,K=2;
 localparam [7:0] RESET=1,SUSPEND=2,RESUME=3,BLIND=4;
 localparam [7:0] OPEN=1,CUT=2,LEFT=4,EST=8,MAYBE=16;
 localparam [3:0] RUN=0,TEST_LINE=1,SLEEPING=2,CHECK_K=3,
                  WAKING=4,LOW=5,HS_WAIT=6,RETURN_HS=7;
 reg [3:0] state;
 reg [1:0] prev;
 reg [19:0] age;
 reg [47:0] edge_at,origin,blind_at,stop_tick,wake_at;
 reg [7:0] quality,current;
 reg traffic,attached,blind;
 wire changed=line_state!=prev;
 wire measured=phy_ready && phy_fs;
 // age = elapsed ticks since the first sample, before the current beat.
 wire qualified=!changed && age==LEVEL-2;
 // Packet silence is independent of physical suspend. Count only between
 // packets, after activity. A filter edit cannot restart the bus observer.
 reg [19:0] quiet_ticks;
 reg between_packets;
 wire idle=active && between_packets && !sop && !asleep && quiet_ticks==QUIET-1;
 wire activity=active && sop && asleep;
 // The FS serial and ULPI receivers share this normalized comparator.
 // HS squelch and a cold, disconnected port are not prolonged SE0.
 wire long_zero=active && fs && attached && !changed && line_state==ZERO && age==LONG_SE0-2;
 assign bus_hint={long_zero,activity,idle};
 always @(posedge clk) begin
   if(!resetn || !active || sop) begin
     quiet_ticks<=0; between_packets<=0; asleep<=0;
   end else if(eop || aborted) begin
     quiet_ticks<=0; between_packets<=1;
   end else if(idle) asleep<=1;
   else if(between_packets && !asleep) quiet_ticks<=quiet_ticks+1'b1;
 end
 // First 16 post-idle samples, oldest in bits 1:0. Hold until the
 // next wake edge so PS can inspect the actual comparator transition.
 reg [4:0] remaining;
 always @(posedge clk) begin
   if(!resetn || !active) remaining<=0;
   else if(state==SLEEPING && line_state!=J) begin
     remaining<=15; wake_samples<={line_state,30'd0};
   end else if(remaining!=0) begin
     remaining<=remaining-1'b1;
     wake_samples<={line_state,wake_samples[31:2]};
   end
   if(!resetn || (active && ticks==0)) wake_samples<=0;
 end
 task automatic report(input [7:0] kind,input [7:0] flags,
                       input [47:0] first,input [47:0] last);
   begin
     push<=1;
     item<={16'b0,flags,kind,last,first};
   end
 endtask
 task automatic begin_event(input [7:0] kind,input [7:0] flags,input [47:0] first);
   begin
     current<=kind; quality<=flags; origin<=first;
     hit<=kind==RESET ? 3'b001 : kind==SUSPEND ? 3'b010 : 3'b100;
     report(kind,flags|OPEN,first,ticks+1'b1);
   end
 endtask
 task automatic finish_event(input [7:0] extra);
   begin
     report(current,quality|extra,origin,ticks);
     current<=0;
   end
 endtask
 always @(posedge clk) begin
   push<=0; hit<=0;
   if(!resetn) begin
     current<=0; blind<=0; probe<=0; state<=RUN;
   end else if(!active) begin
     // Drain both outstanding intervals even when STOP lands inside a probe.
     if(current!=0) finish_event(CUT);
     else if(blind) begin report(BLIND,CUT,blind_at,state==RUN ? stop_tick : ticks); blind<=0; end
     if(current!=0 || state!=RUN) stop_tick<=ticks;
     attached<=0; traffic<=0; probe<=0; state<=RUN;
     age<=0; prev<=3; edge_at<=0; origin<=0;
   end else begin
     prev<=line_state;
     if(changed) begin edge_at<=ticks; age<=0; end
     else if(!(&age)) age<=age+1'b1;
     if(sop || eop) traffic<=1;
     if(fs && line_state==J) attached<=1;
     case(state)
       RUN: if(fs) begin
         if(qualified && line_state==ZERO && attached) begin
           begin_event(RESET,MAYBE,edge_at); state<=LOW;
         end else if(!changed && line_state==J && age==QUIET-2 &&
                     (traffic || edge_at==0)) begin
           begin_event(SUSPEND,traffic ? 8'd0 : LEFT|MAYBE,edge_at);
           state<=SLEEPING;
         end
       end else begin
         // Squelch is not SE0. Only inspect a formerly active HS bus.
         if(sop || eop) begin origin<=ticks+1'b1; age<=0; end
         else if(traffic && ticks-origin>=REVERT-1) begin
           probe<=1; blind<=1; blind_at<=ticks; age<=0;
           state<=TEST_LINE;
         end
       end
       TEST_LINE: begin
         if(!measured) age<=0;
         else if(ticks-blind_at>QUIET) begin
           // Unstable line. Restore HS and expose only the blind interval.
           probe<=0; state<=RETURN_HS;
         end else if(!changed && age>=SETTLE-1) begin
           if(line_state==J) begin
             begin_event(SUSPEND,EST,origin); state<=SLEEPING;
           end else begin
             // SE0 or an unresolved chirp. End time is bounded only by
             // the first returning packet. Never claim chirp detection.
             begin_event(RESET,MAYBE|EST,origin); probe<=0; state<=HS_WAIT;
           end
         end
       end
       SLEEPING: if(line_state!=J) begin
         finish_event(0);
         state<=CHECK_K; wake_at<=ticks;
       end
       // The differential and SE0 comparators can disagree for a few
       // clocks at J -> K. Qualify the new level, not the first sample.
       CHECK_K: if(qualified && line_state==K) begin
         begin_event(RESUME,fs ? 8'd0 : EST,edge_at); state<=WAKING;
       end else if(qualified && line_state==ZERO) begin
         begin_event(RESET,fs ? MAYBE : MAYBE|EST,edge_at);
         probe<=0; state<=fs ? LOW : HS_WAIT;
       end else if(qualified || sop || ticks-wake_at>QUIET) begin
         probe<=0; state<=fs ? RUN : RETURN_HS;
       end
       WAKING: if(line_state!=K) begin
         finish_event(line_state==ZERO ? 8'd0 : MAYBE);
         probe<=0; state<=fs ? RUN : RETURN_HS;
       end
       LOW: if(line_state!=ZERO) begin
         finish_event(0); state<=RUN; traffic<=0;
       end
       HS_WAIT,RETURN_HS: begin
         if(blind && phy_ready && !phy_fs) begin
           report(BLIND,0,blind_at,ticks); blind<=0;
         end
         if(!blind && (state==RETURN_HS || sop)) begin
           if(state==HS_WAIT) finish_event(0);
           origin<=ticks+1'b1; traffic<=sop || eop; state<=RUN;
         end
       end
       default: begin state<=RUN; probe<=0; end
     endcase
   end
 end
endmodule
