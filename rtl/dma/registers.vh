reg [2:0] dma_ctrl;
 wire [63:0] observed,filtered;
 reg [31:0] consumer;
 wire [31:0] producer,finished,dma_status,lost;
 dma_lane stream(.clk(clk),.resetn(resetn),.pclk(pclk),.release_n(release_q[3]),
    .listen(status[0]),.dir(ULPI_DIR),.nxt(ULPI_NXT),.din(din),
    .command(dma_ctrl),.consumed(consumer),.produced(producer),.finished(finished),
    .status(dma_status),.dropped(lost),.observed(observed),.filtered(filtered),
    .awaddr(hp_addr),.awvalid(hp_av),.awready(hp_ar),
    .wdata(hp_data),.wvalid(hp_v),.wlast(hp_l),.wready(hp_r),
    .bvalid(hp_bv),.bresp(hp_resp),.bready(hp_br));
