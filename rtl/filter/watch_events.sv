// Passive tap before retention. A descriptor is valid for one clock.
// Context expires at the next transaction, a discontinuity or a timeout.
module watch_events(
 input wire clk,resetn,fs,valid,sop,eop,rx_error,aborted,crc_ok,
 input wire [2:0] bus_hit,bus_hint,
 input wire [7:0] data, input wire [47:0] ticks,
 input wire [63:0] observed, input wire discontinuity,restart,
 output reg [31:0] flags, output reg [47:0] stamp, output reg [63:0] seq,
 output reg [7:0] pid, output reg [10:0] length,
 output reg [2:0] direction, output reg [10:0] endpoint,
 output reg in_packet
);
 import uba_contract::*;
 function automatic [4:0] crc5(input [10:0] v);
   integer j; reg [4:0] c;
   begin
     c=31;
     for(j=0;j<11;j=j+1) c=(c>>1)^((c[0]^v[j])?5'h14:0);
     crc5=~c;
   end
 endfunction
 reg [7:0] id;
 reg [15:0] token;
 reg [11:0] bytes;
 reg [47:0] start_tick,prev_tick,frame_tick;
 reg [10:0] addr,frame;
 reg [2:0] dir;
 reg split;
 reg [1:0] phase; // 1 awaiting response, 2 optional DATA handshake
 reg have_frame;
 wire [47:0] delay_sop=start_tick-prev_tick;
 // Token timing is SOP-relative. A handshake follows the *end* of
 // DATA, which may itself occupy over a thousand ULPI beats.
 // A FS octet occupies at least 40 ULPI ticks. DATA->ACK is
 // EOP-relative; a token response is measured from the PID instead.
 wire tok_ok=fs ? (delay_sop>=UBA_FS_TOK_MIN && delay_sop<=UBA_FS_TOK_MAX) :
                  (delay_sop>=UBA_HS_TOK_MIN && delay_sop<=UBA_HS_TOK_MAX);
 wire ack_ok=fs ? (delay_sop>=UBA_FS_ACK_MIN && delay_sop<=UBA_FS_ACK_MAX) :
                  (delay_sop>=4 && delay_sop<=UBA_HS_TOK_MAX);
 wire paired=phase==1 ? tok_ok : phase==2 && ack_ok;
 wire token_pid=id==8'h69 || id==8'he1 || id==8'h2d || id==8'hb4;
 wire sof=id==8'ha5;
 wire handshake=id==8'hd2 || id==8'h5a || id==8'h1e || id==8'h96;
 wire payload=id==8'hc3 || id==8'h4b || id==8'h87 || id==8'h0f;
 wire good_pid=(id[7:4]==~id[3:0]);
 wire wrong_length=((token_pid || sof) && bytes!=3) || (handshake && bytes!=1) ||
    (id==8'h78 && bytes!=4) || (payload && (bytes<3 || bytes>1027));
 wire bad_token=(token_pid || sof) && bytes==3 && crc5(token[10:0])!=token[15:11];
 // EXT is followed by a token-format LPM extension with DATA0 PID.
 reg extension;
 wire lpm=extension && id==8'hc3 && bytes==3 && tok_ok;
 wire bad_data=payload && !lpm && bytes>=3 && !crc_ok;
 wire malformed=!good_pid || wrong_length || bad_token || bad_data || rx_error;
 wire [47:0] spacing=start_tick-frame_tick;
 wire [10:0] advance=token[10:0]-frame;
 wire bad_frame=fs ? (spacing<UBA_FS_SOF-64 || spacing>UBA_FS_SOF+64 || advance!=1) :
                     (spacing<UBA_HS_SOF-32 || spacing>UBA_HS_SOF+32 || advance>1);
 wire expire=phase==1 && ticks-prev_tick>(fs ? UBA_FS_TOK_MAX : UBA_HS_TOK_MAX);
 always @(posedge clk) begin
   flags<=0; direction<=0; endpoint<=0; length<=0; pid<=0;
   stamp<=ticks; seq<=observed;
   if(!resetn || discontinuity || aborted || restart) begin
     phase<=0; split<=0; in_packet<=0; have_frame<=0; extension<=0;
     // An epoch is committed on an idle edge. SOP on the next edge
     // belongs to the new program, without any old transaction context.
     if(restart && resetn && !discontinuity && !aborted && sop) begin
       id<=data; bytes<=1; start_tick<=ticks; token<=0; in_packet<=1;
     end
   end else begin
     flags[UBA_EV_RESET]<=bus_hit[0];
     flags[UBA_EV_SUSPEND]<=bus_hit[1];
     flags[UBA_EV_RESUME]<=bus_hit[2];
     flags[UBA_EV_BUS_IDLE]<=bus_hint[0];
     flags[UBA_EV_ACTIVITY]<=bus_hint[1];
     flags[UBA_EV_SE0_LONG]<=bus_hint[2];
     if(bus_hint[0] || bus_hint[2] || bus_hit[0] || bus_hit[1]) begin
       phase<=0; have_frame<=0; split<=0; extension<=0;
     end
     if(sop) begin
       id<=data; bytes<=1; start_tick<=ticks; in_packet<=1;
       token<=0;
     end else if(valid && in_packet) begin
       if(bytes==1) token[7:0]<=data;
       if(bytes==2) token[15:8]<=data;
       if(!(&bytes)) bytes<=bytes+1'b1;
     end
     if(!in_packet && expire) begin
       flags[UBA_EV_RESPONSE_TIMEOUT]<=1; direction<=dir; endpoint<=addr; phase<=0;
     end
     if(eop && in_packet) begin
       in_packet<=0; stamp<=start_tick; pid<=id;
       flags[UBA_EV_PACKET]<=1; flags[UBA_EV_PID_ERROR]<=!good_pid; flags[UBA_EV_CRC5]<=bad_token;
       flags[UBA_EV_CRC16]<=bad_data; flags[UBA_EV_RX_ERROR]<=rx_error; flags[UBA_EV_LENGTH_ERROR]<=wrong_length; flags[UBA_EV_ERROR]<=malformed;
       phase<=0; split<=id==8'h78; extension<=id==8'hf0 && !malformed;
       if((payload || handshake) && paired) begin
         direction<=dir; endpoint<=addr;
       end
       if(!malformed) begin
         flags[UBA_EV_NAK]<=id==8'h5a; flags[UBA_EV_STALL]<=id==8'h1e; flags[UBA_EV_ACK]<=id==8'hd2; flags[UBA_EV_NYET]<=id==8'h96;
         flags[UBA_EV_DATA]<=payload && !lpm; flags[UBA_EV_TOKEN]<=token_pid && !split;
         flags[UBA_EV_SOF]<=sof;
         if(sof) begin
           flags[UBA_EV_SOF_ERROR]<=have_frame && bad_frame;
           frame_tick<=start_tick; frame<=token[10:0]; have_frame<=1;
         end
         if(token_pid && !split) begin
           dir<=id==8'h69 ? 1:id==8'he1 ? 2:id==8'h2d ? 3:4;
           direction<=id==8'h69 ? 1:id==8'he1 ? 2:id==8'h2d ? 3:4;
           addr<=token[10:0]; endpoint<=token[10:0]; phase<=1;
         end else if(payload && !lpm) begin
           length<=bytes-3;
           if(paired && phase==1 && dir!=4) begin
             flags[UBA_EV_SETUP]<=dir==3 && addr[10:7]==0 && bytes==11 && id==8'hc3;
             phase<=2;
           end else begin direction<=0; endpoint<=0; end
         end
       end
       prev_tick<=payload && !lpm ? ticks : start_tick;
     end
   end
 end
endmodule
