// Diagnostic only. Tap the pins BEFORE the frontend or RXCMD override.
// clk270 samples 1/4 cycle before the normal rising edge. No asynchronous
// access to the trace is allowed until frozen crosses back to the reader.
module ulpi_probe(
 input wire clk,clk270,resetn,enable,dir,nxt,oe,stp,
 input wire [7:0] din, input wire [7:0] arm,
 output wire [255:0] stats, input wire sys, input wire [10:0] index,
 output reg [31:0] q
);
 (* ram_style="block" *) reg [31:0] ring[0:2047];
 (* KEEP="TRUE" *) reg [9:0] early;
 always @(posedge clk270) early<={dir,nxt,din};
 reg [9:0] aligned;
 reg d,n,output_en,stop;
 reg [7:0] byte_in;
 always @(posedge clk) begin
   aligned<=early;
   {d,n,byte_in}<={dir,nxt,din};
   {output_en,stop}<={oe,stp};
 end
 reg prev,packet,holding,triggered,frozen;
 reg [7:0] last_arm,last_pid;
 reg [10:0] ptr,hit;
 reg [8:0] tail;
 reg [31:0] bad_count,disc_count,split_count,diff_count,packets,rxerrs,miss;
 wire valid=d && prev && n;
 wire cmd=d && prev && !n;
 wire hostdisc=cmd && byte_in[5:4]==2'b10;
 wire start=valid && !packet;
 wire invalid=start && byte_in[7:4] != ~byte_in[3:0];
 wire orphan=start && byte_in==8'h5a && last_pid!=8'h69;
 wire endpkt=packet && (!d || (cmd && byte_in[5:4]==0));
 // Data is undefined during turnaround, compare only PHY-owned cycles.
 wire differs=({d,n}!=aligned[9:8] && (d || prev || aligned[9])) ||
               (d && prev && aligned[7:0]!=byte_in);
 wire trigger=arm[2:0]==1 ? invalid :
              arm[2:0]==2 ? orphan && last_pid==8'h5a :
              arm[2:0]==3 ? start && byte_in==8'h69 :
              arm[2:0]==4 ? hostdisc :
              arm[2:0]==5 ? differs :
              arm[2:0]==6 ? start && byte_in==8'ha5 :
              arm[2:0]==7 ? orphan : 1'b0;
 wire running=enable && last_arm==arm && arm[2:0]!=0;
 assign stats={miss,rxerrs,packets,diff_count,split_count,disc_count,bad_count,
               last_arm,frozen,triggered,hit,ptr};
 always @(posedge sys) q<=ring[index];
 always @(posedge clk) begin
   if(running && !frozen)
     ring[ptr]<={2'b0,output_en,stop,trigger,invalid,orphan,hostdisc,packet,prev,
                cmd,valid,aligned,d,n,byte_in};
   last_arm<=arm;
   if(!resetn || !running) begin
     prev<=0; packet<=0; triggered<=0; frozen<=0; holding<=0;
     ptr<=0; hit<=0; tail<=0; last_pid<=0;
     bad_count<=0; disc_count<=0; split_count<=0; diff_count<=0;
     packets<=0; rxerrs<=0; miss<=0;
   end else begin
     prev<=d;
     if(start) begin
       packet<=1; last_pid<=byte_in; packets<=packets+1;
       if(invalid) bad_count<=bad_count+1;
       if(orphan) miss<=miss+1;
     end
     if(endpkt) packet<=0;
     if(hostdisc) begin
       disc_count<=disc_count+1;
       if(packet) holding<=1;
     end
     if(holding && valid) split_count<=split_count+1;
     if(valid || endpkt) holding<=0;
     if(differs) diff_count<=diff_count+1;
     if(cmd && byte_in[5:4]==3) rxerrs<=rxerrs+1;
     if(!frozen) begin
       ptr<=ptr+1'b1;
       if(triggered) begin
         tail<=tail+1'b1;
         if(&tail) frozen<=1;
       end else if(trigger) begin
         hit<=ptr; triggered<=1;
       end
     end
   end
 end
endmodule
