// Parallel tap on the source-neutral byte event port. At EOP the last
// 14 payload bytes exclude the received CRC. Consumers must qualify the
// result by length, PID and RX status before using it.
module usb_data_evidence(
 input wire clk,valid,sop, input wire [7:0] data,
 output wire crc_ok, output wire [111:0] payload_end
);
 // A separate byte-at-a-time checker covers all payload bytes and both
 // received CRC bytes. Only a complete DATA packet can use this sideband.
 function automatic [15:0] next_crc(input [15:0] c,input [7:0] d);
   integer i;
   reg [15:0] r;
   begin
     r=c^{8'd0,d};
     for(i=0;i<8;i=i+1) r=(r>>1)^(r[0]?16'ha001:16'd0);
     next_crc=r;
   end
 endfunction
 reg [15:0] crc;
 reg [127:0] recent;
 always @(posedge clk) begin
   if(sop) crc<=16'hffff;
   else if(valid) begin
     crc<=next_crc(crc,data);
     recent<={data,recent[127:8]};
   end
 end
 assign crc_ok=crc==16'hb001;
 assign payload_end=recent[111:0];
endmodule
