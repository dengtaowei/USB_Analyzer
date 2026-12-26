// One instruction. Compute both masked windows directly from the stream.
// Delay by two bytes so that neither CRC byte is ever compared, even for NOT.
module watch_step(
 input wire clk,valid,sop, input wire [7:0] data,
 input wire [351:0] cfg, input wire [31:0] flags,
 input wire [10:0] endpoint,length, input wire [2:0] direction, input wire [7:0] pid,
 output wire qualifies, scope
);
 import uba_contract::*;
 wire [4:0] code=cfg[4:0];
 wire [31:0] spec=cfg[223:192];
 wire [1:0] equal_result, complete;
 reg [15:0] delayed;
 reg [11:0] pos;
 always @(posedge clk) begin
   if(sop) pos<=0;
   else if(valid) begin
     delayed<={data,delayed[15:8]};
     if(!(&pos)) pos<=pos+1'b1;
   end
 end
 genvar w,j;
 for(w=0;w<2;w=w+1) begin: window
   wire [9:0] off=spec[10*w+:10];
   wire [31:0] value=cfg[224+64*w+:32], mask=cfg[256+64*w+:32];
   reg [3:0] passed,seen;
   for(j=0;j<4;j=j+1) begin: lane
     wire [7:0] m=mask[j*8+:8];
     always @(posedge clk) begin
       if(sop) begin passed[j]<=1; seen[j]<=m==0; end
       else if(valid && pos==off+2+j) begin
         passed[j]<=((delayed[7:0]^value[j*8+:8])&m)==0;
         seen[j]<=1;
       end
     end
   end
   assign complete[w]=&seen;
   assign equal_result[w]=(&passed)^spec[20+w];
 end
 wire masked=|cfg[287:256] || |cfg[351:320];
 // A missing byte cannot satisfy a NOT probe. A complete OR sibling
 // may still qualify independently.
 wire [1:0] satisfied=complete & equal_result;
 wire windows_ok=!masked || (flags[UBA_EV_DATA] && (cfg[30] ? |satisfied : &satisfied));
 wire ep_ok=(!cfg[15] || (direction!=0 && cfg[14:8]==endpoint[6:0])) &&
            (!cfg[20] || (direction!=0 && cfg[19:16]==endpoint[10:7])) &&
            (cfg[23:21]==0 || cfg[23:21]==direction);
 wire length_ok=length>=cfg[74:64] && length<=cfg[85:75];
 wire pid_ok=!cfg[28] || (flags[UBA_EV_PACKET] && pid[3:0]==cfg[27:24]);
 // Consecutive counts only break on another outcome of the same kind.
 assign scope=ep_ok && ((code>=UBA_EV_NAK && code<=UBA_EV_NYET) ? (|flags[UBA_EV_NYET:UBA_EV_NAK] || flags[UBA_EV_DATA] || flags[UBA_EV_RESPONSE_TIMEOUT]) :
                       (code==UBA_EV_DATA || code==UBA_EV_SILENCE || code==UBA_EV_SETUP) ? flags[UBA_EV_DATA] :
                       code==UBA_EV_TOKEN ? flags[UBA_EV_TOKEN] : flags[UBA_EV_PACKET]);
 assign qualifies=ep_ok && pid_ok && length_ok && windows_ok &&
                  (code==UBA_EV_SILENCE ? flags[UBA_EV_DATA] : flags[code]);
endmodule
