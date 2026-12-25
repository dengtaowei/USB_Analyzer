// AXI3 write-only ring. One response outstanding. Each page is published
// only after all 32 bursts completed. Page numbers wrap modulo 2^32.
module hp_writer #(parameter PAGE_BITS=14) (
 input wire clk,resetn,empty,input wire [63:0] head,output wire pop,
 input wire [31:0] consumed,output reg [31:0] produced,finished,
 output reg fault,output wire blocked,
 output wire [31:0] awaddr,output wire awvalid,input wire awready,
 output wire [63:0] wdata,output wire wvalid,wlast,input wire wready,
 input wire bvalid,input wire [1:0] bresp,output wire bready
);
 localparam IDLE=0,WRITE=1,RESPONSE=2;
 reg [1:0] state;
 reg [4:0] burst;
 reg [3:0] beat;
 reg [63:0] line [0:15];
 reg pad,terminal,address_done,data_done;
 wire [31:0] pending=produced-consumed;
 assign blocked=pending >= (32'd1<<PAGE_BITS);
 assign awaddr=32'h38000000 | {{(20-PAGE_BITS){1'b0}},produced[PAGE_BITS-1:0],burst,7'b0};
 assign awvalid=state==WRITE && !address_done;
 assign wvalid=state==WRITE && !data_done;
 assign wdata=line[beat];
 assign wlast=beat==15;
 assign pop=state==IDLE && !fault && !blocked && !empty && !pad;
 assign bready=state==RESPONSE;
 always @(posedge clk) begin
   if(!resetn) begin
     produced<=0; finished<=0; fault<=0; state<=IDLE;
     burst<=0; beat<=0; pad<=0; terminal<=0; address_done<=0; data_done<=0;
   end else case(state)
    IDLE: if(!fault && !blocked && (pad || !empty)) begin
      // Stage an entire burst before taking ownership of the AXI channel.
      line[beat]<=pad ? 64'b0 : head;
      beat<=beat+1'b1;
      if(!pad && (head[63:56]==8'hf0 || head[63:56]==8'hff)) begin
        pad<=1; terminal<=head[63:56]==8'hff;
      end
      if(beat==15) begin address_done<=0; data_done<=0; state<=WRITE; end
    end
    WRITE: begin
      if(awvalid && awready) address_done<=1;
      if(wvalid && wready) begin
        beat<=beat+1'b1;
        if(wlast) data_done<=1;
      end
      if((address_done || (awvalid && awready)) &&
         (data_done || (wlast && wvalid && wready))) state<=RESPONSE;
    end
    RESPONSE: if(bvalid) begin
      state<=IDLE;
      if(bresp!=0) fault<=1;
      else begin
        burst<=burst+1'b1;
        if(burst==31) begin
          produced<=produced+1'b1; pad<=0; terminal<=0;
          if(terminal) finished<=finished+1'b1;
        end
      end
    end
    default: fault<=1;
   endcase
 end
endmodule
