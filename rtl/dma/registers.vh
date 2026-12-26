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
 wire [1:0] serial_line;
 wire [31:0] wake_trace;
 wire bus_valid,bus_loss;
 wire [127:0] bus_item;
 wire bus_pop=state==DECODE && !bad && wr && addr==32'h43d40240 && wd==1;
 wire fs_dir,fs_nxt;
 wire [7:0] fs_data;
 fs_serial_rx serial_receiver(.clk(pclk),.resetn(release_q[3]),.enable(serial_active),
    .differential(din[1]),.se0(din[2]),.dir(fs_dir),.nxt(fs_nxt),.data(fs_data),.line_state(serial_line));
 dma_lane stream(.clk(clk),.resetn(resetn),.pclk(pclk),.release_n(release_q[3]),
    .line_state(serial_active ? serial_line : sensed),.probe(probe),
    .wake_trace(wake_trace),.bus_valid(bus_valid),.bus_loss(bus_loss),.bus_item(bus_item),.bus_pop(bus_pop),
    .phy_fs(status[4]),.listen(status[0]),.dir(serial_active ? fs_dir : ULPI_DIR),
    .nxt(serial_active ? fs_nxt : ULPI_NXT),.din(serial_active ? fs_data : din),
    .watch_cfg(watch_cfg),.generation(generation),.acknowledged(acknowledged),.applied(applied),.watch_status(watch_status),
    .external_pin(WATCH_IN),.pulse(pulse),.pulse_enable(pulse_enable),
    .command(dma_ctrl),.cfg(filter_cfg),.consumed(consumer),.produced(producer),.finished(finished),
    .status(dma_status),.dropped(lost),.observed(observed),.filtered(filtered),
    .awaddr(hp_addr),.awvalid(hp_av),.awready(hp_ar),
    .wdata(hp_data),.wvalid(hp_v),.wlast(hp_l),.wready(hp_r),
    .bvalid(hp_bv),.bresp(hp_resp),.bready(hp_br));
