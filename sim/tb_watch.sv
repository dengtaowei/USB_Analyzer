module tb_watch;
 bit fs=0,clk=0,resetn=0,active=0;
 always #5 clk=~clk;
 reg valid=0,sop=0,eop=0,rx_error=0,aborted=0,cmd=0,external_pin=0,discontinuity=0;
 reg [7:0] data=0;
 reg [47:0] ticks=0;
 reg [63:0] observed=0;
 reg [1535:0] program_words;
 reg [31:0] generation=1;
 wire safe_boundary,stop_due,pulse,pulse_enable,crc_ok;
 wire [511:0] summary;
 wire [111:0] payload_end;
 usb_data_evidence evidence(.*);
 reg [2:0] injected=0;
 reg [1:0] line_state=0;
 bit fast;
 wire [2:0] hints[0:1];
 wire [2:0] detected[0:1];
 wire [1:0] paused,probe;
 wire [2:0] bus_hit=injected | detected[fast];
 wire [2:0] bus_hint=hints[fast];
 wire asleep=paused[fast];
 for(genvar g=0;g<2;g=g+1) begin: observers
 bus_monitor #(.QUIET(g==1 ? 1024 : 180000),.REVERT(g==1 ? 1150 : 195000),
               .SETTLE(g==1 ? 30 : 600),.LONG_SE0(g==1 ? 1700 : 600000)) observer(.clk(clk),.resetn(resetn),.active(active),
   .fs(fs),.sop(sop),.eop(eop),.aborted(aborted),.ticks(ticks),.line_state(line_state),
   .phy_ready(1'b1),.phy_fs(fs || probe[g]),.probe(probe[g]),.hit(detected[g]),.bus_hint(hints[g]),.asleep(paused[g]));
 end
 watch_engine dut(.data_trigger(1'b0),.data_stamp(48'd0),.*);
 integer f,out,n,i,row,rc,seen_stop,high;
 reg [20:0] value;
 initial begin
   repeat(15) @(negedge clk); // allow the global startup reset to settle in gate simulation
   f=$fopen("watch.in","r");out=$fopen("watch.out","w");
   if(!f || !out) $fatal(1,"missing files");
   while(!$feof(f)) begin
     rc=$fscanf(f,"%h %d %d %d",program_words,n,fs,fast);
     if(rc==4) begin
       resetn=0;active=0; observed=0; ticks=0;
       repeat(3) @(negedge clk);
       // The board arms only after the pclk observer has seen an idle cycle.
       resetn=1; @(negedge clk);
       active=1; seen_stop=-1; high=0;
       for(i=0;i<n;i=i+1) begin
         if($fscanf(f,"%h",value)!=1) $fatal(1,"short stimulus");
         {line_state,injected,discontinuity,external_pin,cmd,aborted,rx_error,eop,sop,valid,data}=value;
         ticks=i;
         @(negedge clk);
         if(sop) observed=observed+1;
         if(pulse_enable && pulse) high=high+1;
         if(stop_due && seen_stop==-1) seen_stop=i;
       end
       $fdisplay(out,"%h %d %d",summary,seen_stop,high);
     end
   end
   $fclose(out);
   $finish;
 end
endmodule
