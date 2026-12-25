module dma_lane (
 input wire clk,resetn,pclk,release_n,listen,dir,nxt,input wire [7:0] din,
 input wire [2:0] command,input wire [31:0] consumed,
 output wire [31:0] produced,finished,status,dropped,
 output wire [63:0] observed,filtered,
 output wire [31:0] awaddr,output wire awvalid,input wire awready,
 output wire [63:0] wdata,output wire wvalid,wlast,input wire wready,
 input wire bvalid,input wire [1:0] bresp,output wire bready
);
 wire [63:0] head;
 wire valid,pop,blocked,fault,running,source_ready,idle_selected,source_failed;
 capture_stream records(.clk(clk),.resetn(resetn),.pclk(pclk),.release_n(release_n),
   .listen(listen),.dir(dir),.nxt(nxt),.din(din),.command(command),
   .observed(observed),.filtered(filtered),.dropped(dropped),.running(running),
   .source_ready(source_ready),.idle_selected(idle_selected),.source_failed(source_failed),
   .out_data(head),.out_valid(valid),.out_ready(pop));
 assign status={26'd0,source_failed,idle_selected,blocked,fault || source_failed,source_ready,running};
 hp_writer writer(.empty(!valid),.*);
endmodule
