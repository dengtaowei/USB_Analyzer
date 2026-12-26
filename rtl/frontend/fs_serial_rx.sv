// USB3300 3-pin receive-only path. D1 is differential J/K and D2 is SE0.
// Sample near the bit centre and re-align on each edge. Recreate the
// DIR/NXT/RXCMD subset consumed by ulpi_rx, including its turnaround beat.
// This module has no connection to the transmit pins.
module fs_serial_rx (
 input wire clk, resetn, enable, differential, se0,
 output wire dir, nxt, output wire [7:0] data, output wire [1:0] line_state
);
 (* ASYNC_REG="TRUE" *) reg [1:0] line_q, zero_q;
 always @(posedge clk) begin
   line_q<={line_q[0],differential};
   zero_q<={zero_q[0],se0};
 end
 wire j=line_q[1], z=zero_q[1];
 assign line_state=z ? 2'd0 : {~j,j};
 reg prev_j, prev_z, last_bit;
 reg [2:0] phase, bits, ones;
 reg [7:0] shift, octet;
 reg [15:0] age;
 reg receiving, error_seen, strobe, finish, report_error;
 reg [1:0] state_hold, state_value;
 wire transition=j!=prev_j;
 wire sample=!transition && phase==1 && !z;
 wire bit_in=j==last_bit;
 wire [7:0] assembled={bit_in,shift[7:1]};
 wire eop=z && prev_z;
 wire overrun=age==16'hffff;
 // Hold RXCMD for a turnaround plus two stable cycles on state changes.
 // An error gets a final RxActive+RxError beat before RxActive falls.
 assign dir=enable && (receiving || finish || |state_hold);
 assign nxt=strobe;
 assign data=strobe ? octet : {2'b0,finish && report_error,receiving || finish,2'b0,state_value};

 always @(posedge clk) begin
   if(!resetn || !enable) begin
     prev_j<=1; prev_z<=0; last_bit<=1; phase<=0;
     bits<=0; ones<=0; shift<=8'hff; octet<=0; age<=0;
     receiving<=0; error_seen<=0; strobe<=0; finish<=0; report_error<=0;
     state_hold<=0; state_value<=1;
   end else begin
     prev_j<=j; prev_z<=z;
     if(transition) phase<=2;
     else if(phase==0) phase<=4;
     else phase<=phase-1'b1;
     strobe<=0; finish<=0;
     if(state_hold!=0) state_hold<=state_hold-1'b1;
     if(eop && state_value!=0) begin state_hold<=3; state_value<=0; end
     else if(!z && !prev_z && !transition && state_value!={~j,j}) begin
       state_hold<=3; state_value<={~j,j};
     end
     if(receiving) age<=age+1'b1;
     if(eop || overrun) begin
       shift<=8'hff; last_bit<=1; age<=0; receiving<=0;
       if(receiving) begin
         finish<=1;
         report_error<=error_seen || bits!=0 || ones==6 || overrun;
       end
     end else if(sample) begin
       last_bit<=j;
       if(!receiving) begin
         shift<=assembled;
         if(assembled==8'h80) begin
           receiving<=1; age<=0; bits<=0; ones<=1; error_seen<=0;
         end
       end else if(ones==6) begin
         if(bit_in) error_seen<=1;
         ones<=0;
       end else begin
         ones<=bit_in ? ones+1'b1 : 0;
         shift<=assembled; bits<=bits+1'b1;
         if(bits==7) begin octet<=assembled; strobe<=1; end
       end
     end
   end
 end
endmodule
