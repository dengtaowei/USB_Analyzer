module dma_lane (
 input wire clk,resetn,pclk,release_n,phy_fs,listen,dir,nxt,input wire [7:0] din,
 input wire [1:0] line_state,output wire probe,input wire bus_pop,
 output wire [31:0] wake_trace,
 output wire bus_valid,bus_loss,output wire [127:0] bus_item,
 input wire [2:0] command,input wire [31:0] consumed,
 input wire [524:0] cfg,
 input wire [1535:0] watch_cfg,input wire [31:0] generation,
 input wire external_pin,output wire pulse,pulse_enable,
 output wire [31:0] acknowledged,applied,output wire [511:0] watch_status,
 output wire [31:0] produced,finished,status,dropped,
 output wire [63:0] observed,filtered,
 output wire [31:0] awaddr,output wire awvalid,input wire awready,
 output wire [63:0] wdata,output wire wvalid,wlast,input wire wready,
 input wire bvalid,input wire [1:0] bresp,output wire bready
);
 wire [63:0] head;
 wire valid,pop,blocked,fault,running,source_ready,filter_selected,source_failed;
 capture_stream records(.clk(clk),.resetn(resetn),.pclk(pclk),.release_n(release_n),
   .line_state(line_state),.probe(probe),.bus_pop(bus_pop),
   .wake_trace(wake_trace),.bus_valid(bus_valid),.bus_loss(bus_loss),.bus_item(bus_item),
   .generation(generation),.watch_cfg(watch_cfg),.acknowledged(acknowledged),.applied(applied),.watch_status(watch_status),
   .external_pin(external_pin),.pulse(pulse),.pulse_enable(pulse_enable),
   .phy_fs(phy_fs),.listen(listen),.dir(dir),.nxt(nxt),.din(din),.command(command),.cfg(cfg),
   .observed(observed),.filtered(filtered),.dropped(dropped),.running(running),
   .source_ready(source_ready),.filter_selected(filter_selected),.source_failed(source_failed),
   .out_data(head),.out_valid(valid),.out_ready(pop));
 assign status={26'd0,source_failed,filter_selected,blocked,fault || source_failed,source_ready,running};
 hp_writer writer(.empty(!valid),.*);
endmodule
