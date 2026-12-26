reg [2:0] dma_ctrl;
 reg [522:0] filter_cfg;
 reg [1535:0] watch_cfg;
 reg [31:0] generation;
 wire [31:0] acknowledged,applied;
 wire [511:0] watch_status;
 wire pulse,pulse_enable;
 assign WATCH_OUT=pulse_enable ? pulse : 1'bz;
 wire [63:0] observed,filtered;
 reg [31:0] consumer;
 wire [31:0] producer,finished,dma_status,lost;
 dma_lane stream(.clk(clk),.resetn(resetn),.pclk(pclk),.release_n(release_q[3]),
    .listen(status[0]),.dir(ULPI_DIR),.nxt(ULPI_NXT),.din(din),
    .watch_cfg(watch_cfg),.generation(generation),.acknowledged(acknowledged),.applied(applied),.watch_status(watch_status),
    .external_pin(WATCH_IN),.pulse(pulse),.pulse_enable(pulse_enable),
    .command(dma_ctrl),.cfg(filter_cfg),.consumed(consumer),.produced(producer),.finished(finished),
    .status(dma_status),.dropped(lost),.observed(observed),.filtered(filtered),
    .awaddr(hp_addr),.awvalid(hp_av),.awready(hp_ar),
    .wdata(hp_data),.wvalid(hp_v),.wlast(hp_l),.wready(hp_r),
    .bvalid(hp_bv),.bresp(hp_resp),.bready(hp_br));
