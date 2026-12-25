// Source-neutral packet event port. A source may not be stalled.
// First valid byte carries SOP. EOP is a separate cycle and carries error/abort.
// accept falls between packets at STOP. Every SOP must have a closing EOP.
// idle_bus is high only at a clean bus boundary when arming a new run.
module packet_encoder #(parameter FLUSH_BITS=19) (
 input wire clk, resetn, run, listen, idle_bus,
 input wire valid, sop, eop, rx_error, aborted, input wire [7:0] data,
 output wire accept, output reg [47:0] ticks,
 input wire full, output reg push, output reg [63:0] word,
 output reg active, output reg [31:0] dropped, output reg [63:0] observed
);
 reg [FLUSH_BITS-1:0] age;
 reg [55:0] payload;
 reg [2:0] used;
 reg [31:0] missing;
 reg inside_packet, aligned;
 assign accept = active && aligned && listen && (run || inside_packet);
 wire send_data = valid && !sop && used==6;
 wire packet_word = sop || send_data || eop;
 wire send_gap = missing!=0 && !inside_packet && !sop;
 wire finish = active && !run && !inside_packet && missing==0;
 wire flush = (&age) && !inside_packet && !sop && !finish && !send_gap;
 always @* begin
   push = active && !full && (finish || send_gap || flush ||
                            (missing==0 && packet_word && !aborted));
   if(finish) word={8'hff,56'b0};
   else if(send_gap) word={8'he0,24'b0,missing};
   else if(flush) word={8'hf0,56'b0};
   else if(sop) word={8'h80,ticks,data};
   else if(eop) word={4'h4,rx_error,used,payload};
   else word={8'h07,data,payload[47:0]};
 end

 always @(posedge clk) begin
   if(!resetn || !active) begin
     active<=resetn && run;
     aligned<=0; inside_packet<=0; missing<=0; payload<=0; used<=0;
     ticks<=0; age<=0;
     if(!resetn || run) begin dropped<=0; observed<=0; end
   end else begin
     ticks<=ticks+1'b1;
     if(idle_bus) aligned<=1;
     if(!(&age)) age<=age+1'b1;
     if(flush && push) age<=0;
     if(finish && push) active<=0;
     if(sop) begin observed<=observed+1'b1; inside_packet<=1; used<=0; payload<=0; end
     else if(eop) begin inside_packet<=0; used<=0; end
     else if(valid) begin
       if(used==6) begin used<=0; payload<=0; end
       else begin payload[used*8+:8]<=data; used<=used+1'b1; end
     end
     if(send_gap && push) missing<=0;
     // The first failed word loses this packet. Count further SOPs once each.
     if((missing==0 && packet_word && (full || aborted)) || (missing!=0 && sop)) begin
       if(!(&missing)) missing<=missing+1'b1;
       if(!(&dropped)) dropped<=dropped+1'b1;
     end
   end
 end
endmodule
