// Navigator USB analyzer. UBA_DMA enables the AXI HP0 stream alongside BRAM.
module usb_analyzer(
`ifdef UBA_DMA
 input WATCH_IN, output WATCH_OUT,
`endif
 input ULPI_CLK, ULPI_DIR, ULPI_NXT, output ULPI_RESET, ULPI_STP,
 inout ULPI_D0,ULPI_D1,ULPI_D2,ULPI_D3,ULPI_D4,ULPI_D5,ULPI_D6,ULPI_D7,
 input sys_clk,
 inout [53:0] MIO, inout PS_SRSTB, PS_CLK, PS_PORB,
 inout DDR_CAS_n, DDR_CKE, DDR_Clk_n, DDR_Clk, DDR_CS_n, DDR_DRSTB, DDR_ODT,
 inout DDR_RAS_n, DDR_WEB, DDR_VRN, DDR_VRP,
 inout [2:0] DDR_BankAddr, inout [14:0] DDR_Addr, inout [3:0] DDR_DM,
 inout [31:0] DDR_DQ, inout [3:0] DDR_DQS_n, DDR_DQS,
 inout scl, sda
);
 wire fb,fb_b,raw,clk,locked,psresetn;
 MMCME2_BASE #(.CLKIN1_PERIOD(20.0),.CLKFBOUT_MULT_F(18.0),.DIVCLK_DIVIDE(1),
  .CLKOUT0_DIVIDE_F(15.0)) mm(.CLKIN1(sys_clk),.CLKFBIN(fb_b),.CLKFBOUT(fb),
  .CLKOUT0(raw),.LOCKED(locked),.PWRDWN(1'b0),.RST(1'b0));
 BUFG b0(.I(fb),.O(fb_b));
 BUFG b1(.I(raw),.O(clk));
 wire arstn=locked & psresetn;
 (* ASYNC_REG="TRUE" *) reg [7:0] rst_pipe=0;
 always @(posedge clk or negedge arstn)
   if(!arstn) rst_pipe<=0; else rst_pipe<={rst_pipe[6:0],1'b1};
 wire resetn=rst_pipe[7];
 wire scli,sclo,sclt,sdai,sdao,sdat;
 IOBUF c0(.I(sclo),.O(scli),.T(sclt),.IO(scl));
 IOBUF c1(.I(sdao),.O(sdai),.T(sdat),.IO(sda));
 wire [11:0] arid,awid,wid;
 wire [31:0] araddr,awaddr,wdata;
 wire [3:0] arlen,awlen,wstrb;
 wire [2:0] arsize,awsize;
 wire arvalid,awvalid,wvalid,rlast,wlast,rready,bready;
 reg [11:0] id;
 reg [31:0] addr,wd,rd;
 reg [1:0] resp;
 reg [3:0] remain;
 reg [2:0] state;
 reg wr,bad;
 localparam IDLE=0,WDATA=1,DECODE=2,ADDR=3,DATA=4,RESP=5;
 wire arready=state==IDLE && !awvalid && resetn;
 wire awready=state==IDLE && resetn;
 wire wready=state==WDATA;
 wire rvalid=state==RESP && !wr;
 wire bvalid=state==RESP && wr;
 assign rlast=remain==0;
 wire irq;
`ifdef UBA_DMA
 `include "hp_ports.vh"
`else
 system_ps7_0 ps(
`endif
  .MIO(MIO),.PS_SRSTB(PS_SRSTB),.PS_CLK(PS_CLK),.PS_PORB(PS_PORB),
  .DDR_CAS_n(DDR_CAS_n),.DDR_CKE(DDR_CKE),.DDR_Clk_n(DDR_Clk_n),.DDR_Clk(DDR_Clk),
  .DDR_CS_n(DDR_CS_n),.DDR_DRSTB(DDR_DRSTB),.DDR_ODT(DDR_ODT),.DDR_RAS_n(DDR_RAS_n),
  .DDR_WEB(DDR_WEB),.DDR_VRN(DDR_VRN),.DDR_VRP(DDR_VRP),.DDR_BankAddr(DDR_BankAddr),
  .DDR_Addr(DDR_Addr),.DDR_DM(DDR_DM),.DDR_DQ(DDR_DQ),.DDR_DQS_n(DDR_DQS_n),.DDR_DQS(DDR_DQS),
  .I2C0_SDA_I(sdai),.I2C0_SDA_O(sdao),.I2C0_SDA_T(sdat),
  .I2C0_SCL_I(scli),.I2C0_SCL_O(sclo),.I2C0_SCL_T(sclt),
  .FCLK_RESET0_N(psresetn),.IRQ_F2P(irq),.M_AXI_GP0_ACLK(clk),
  .M_AXI_GP0_ARADDR(araddr),.M_AXI_GP0_ARVALID(arvalid),.M_AXI_GP0_ARREADY(arready),
  .M_AXI_GP0_ARID(arid),.M_AXI_GP0_ARLEN(arlen),.M_AXI_GP0_ARSIZE(arsize),
  .M_AXI_GP0_RVALID(rvalid),.M_AXI_GP0_RREADY(rready),.M_AXI_GP0_RDATA(rd),
  .M_AXI_GP0_RID(id),.M_AXI_GP0_RRESP(resp),.M_AXI_GP0_RLAST(rlast),
  .M_AXI_GP0_AWADDR(awaddr),.M_AXI_GP0_AWVALID(awvalid),.M_AXI_GP0_AWREADY(awready),
  .M_AXI_GP0_AWID(awid),.M_AXI_GP0_AWLEN(awlen),.M_AXI_GP0_AWSIZE(awsize),
  .M_AXI_GP0_WDATA(wdata),.M_AXI_GP0_WVALID(wvalid),.M_AXI_GP0_WREADY(wready),
  .M_AXI_GP0_WID(wid),.M_AXI_GP0_WLAST(wlast),.M_AXI_GP0_WSTRB(wstrb),
  .M_AXI_GP0_BID(id),.M_AXI_GP0_BRESP(resp),.M_AXI_GP0_BVALID(bvalid),.M_AXI_GP0_BREADY(bready));

assign irq=1'b0;
 reg [4:0] control=1;
 reg serial_fs=0;
 // Compensate the ULPI input clock tree, as in the Device implementation.
 wire hold_mmcm; wire pclk, ufb, ufb_b, uclk, ulock;
 MMCME2_BASE #(.CLKIN1_PERIOD(16.667),.CLKFBOUT_MULT_F(15.0),
  .DIVCLK_DIVIDE(1),.CLKOUT0_DIVIDE_F(15.0)) deskew(
  .CLKIN1(ULPI_CLK),.CLKFBIN(ufb_b),.CLKFBOUT(ufb),.CLKOUT0(uclk),
  .LOCKED(ulock),.PWRDWN(1'b0),.RST(hold_mmcm));
 BUFG feedback(.I(ufb),.O(ufb_b));
 BUFG bp(.I(uclk),.O(pclk));
 reg [15:0] hold=0;
 always @(posedge clk) if(!resetn) hold<=0; else if(!(&hold)) hold<=hold+1'b1;
 assign hold_mmcm=!(&hold);
 (* DONT_TOUCH="TRUE" *) OBUFT release_reset(.I(1'b0),.T(1'b1),.O(ULPI_RESET));
 (* ASYNC_REG="TRUE" *) reg [3:0] release_q=0;
 always @(posedge pclk or negedge ulock)
  if(!ulock) release_q<=0; else release_q<={release_q[2:0],1'b1};
 wire [7:0] din,dout;
 wire serial_request,serial_hold,serial_active;
 wire oe;
 wire [31:0] status,ident,count,activity;
 wire we;
 wire [13:0] index;
 wire [63:0] record;
 IOBUF data0(.IO(ULPI_D0),.I(serial_hold ? 1'b0 : dout[0]),.O(din[0]),.T(!oe && !serial_hold));
 IOBUF data1(.IO(ULPI_D1),.I(dout[1]),.O(din[1]),.T(!oe));
 IOBUF data2(.IO(ULPI_D2),.I(dout[2]),.O(din[2]),.T(!oe));
 IOBUF data3(.IO(ULPI_D3),.I(dout[3]),.O(din[3]),.T(!oe));
 IOBUF data4(.IO(ULPI_D4),.I(dout[4]),.O(din[4]),.T(!oe));
 IOBUF data5(.IO(ULPI_D5),.I(dout[5]),.O(din[5]),.T(!oe));
 IOBUF data6(.IO(ULPI_D6),.I(dout[6]),.O(din[6]),.T(!oe));
 IOBUF data7(.IO(ULPI_D7),.I(dout[7]),.O(din[7]),.T(!oe));
 wire probe;
 wire [1:0] sensed;
`ifndef UBA_DMA
 assign probe=0;
`endif
 wire [191:0] diag;
 wire [191:0] d2;
 wire [127:0] sync2;
 wire [4:0] phy_control;
 cdc_snapshot #(.WIDTH(6)) phy_command(.src_clk(clk),.dst_clk(pclk),
    .src({serial_fs,control}),.dst({serial_request,phy_control}));
 monitor_diag rx(pclk,release_q[3],ULPI_DIR,ULPI_NXT,din,dout,ULPI_STP,oe,
            phy_control,serial_request,serial_hold,serial_active,status,ident,activity,count,we,index,record,diag,probe,sensed);
 cdc_snapshot #(.WIDTH(320)) phy_snapshot(.src_clk(pclk),.dst_clk(clk),
    .src({diag,status,ident,count,activity}),.dst({d2,sync2}));
 (* ram_style="block" *) reg [63:0] bufmem [0:16383];
 always @(posedge pclk) if(we) bufmem[index]<=record;
`ifdef UBA_DMA
 `include "registers.vh"
`endif
 reg [63:0] q;
 always @(posedge clk) q<=bufmem[addr[16:3]];
 always @(posedge clk) begin
  if(!resetn) begin
   state<=IDLE; wr<=0; remain<=0; control<=1; serial_fs<=0;
`ifdef UBA_DMA
   dma_ctrl<=0; consumer<=0; filter_cfg<=0; watch_cfg<=0; generation<=0;
`endif
   resp<=0; rd<=0; id<=0; wd<=0; addr<=0; bad<=0;
  end else case(state)
   IDLE: begin
    resp<=0; rd<=0;
    if(awvalid) begin
     id<=awid; addr<=awaddr; wr<=1; bad<=awlen!=0 || awsize!=2; state<=WDATA;
    end else if(arvalid) begin
     id<=arid; addr<=araddr; wr<=0; remain<=arlen;
     bad<=arlen!=0 || arsize!=2; state<=DECODE;
    end
   end
   WDATA: if(wvalid) begin
    bad<=bad || wstrb!=15 || wid!=id || !wlast;
    wd<=wdata; if(wlast) state<=DECODE;
   end
   DECODE: begin
    state<=RESP;
    if(bad || addr[1:0]!=0) resp<=2;
`ifdef UBA_DMA
    else if(wr && addr[31:8]==24'h43d401 && addr[7:2]<48 && generation==acknowledged)
        watch_cfg[addr[7:2]*32+:32]<=wd;
    else if(wr && addr==32'h43d401c0 && generation==acknowledged && wd!=0)
        generation<=wd;
    else if(!wr && addr==32'h43d401c0) rd<=acknowledged;
    else if(!wr && addr==32'h43d401c8) rd<=applied;
    else if(!wr && addr==32'h43d40244) rd<=wake_trace;
    else if(!wr && addr==32'h43d40240) rd<={30'd0,bus_loss,bus_valid};
    else if(!wr && addr[31:4]==28'h43d4025) rd<=bus_item[addr[3:2]*32+:32];
    else if(wr && addr==32'h43d40240 && wd==1) resp<=0; // explicit FIFO pop
    else if(!wr && addr==32'h43d401c4) rd<=32'h45565432;
    else if(!wr && addr[31:6]==(32'h43d40200>>6)) rd<=watch_status[addr[5:2]*32+:32];
    else if(wr && addr==32'h43d40040 && wd<=5 &&
        (wd[2:1]==dma_ctrl[2:1] || (!wd[0] && !dma_ctrl[0] && !dma_status[0])))
        dma_ctrl<=wd[2:0];
    else if(wr && !dma_ctrl[0] && !dma_status[0] && addr==32'h43d40074 && wd[31:13]==0)
        {filter_cfg[524:523],filter_cfg[10:0]}<=wd[12:0];
    else if(wr && !dma_ctrl[0] && !dma_status[0] && addr[31:6]==(32'h43d400c0>>6))
        filter_cfg[11+addr[5:2]*32+:32]<=wd;
    else if(wr && addr==32'h43d40044 && (wd-consumer)<=(producer-consumer)) consumer<=wd;
    else if(addr==32'h43d40018 && control==0 && !dma_ctrl[0] && !dma_status[0] && wr && wd<=1) serial_fs<=wd[0];
    else if(addr==32'h43d40004 && !dma_ctrl[0] && !dma_status[0] && wr && wd[31:5]==0 && (wd[1:0]!=3 || wd==11)) control<=wd[4:0];
`else
    else if(addr==32'h43d40004 && wr && wd[31:5]==0 && (wd[1:0]!=3 || wd==11)) control<=wd[4:0];
`endif
    else if(!wr && addr[31:17]==(32'h43d60000>>17)) state<=ADDR;
`ifdef UBA_DMA
    else if(!wr && addr[31:6]==(32'h43d400c0>>6)) rd<=filter_cfg[11+addr[5:2]*32+:32];
    else if(!wr && addr[31:7]==(32'h43d40000>>7)) case(addr[6:2])
`else
    else if(!wr && addr[31:6]==(32'h43d40000>>6)) case(addr[5:2])
`endif
     0: rd<=32'h55414e31;
     1: rd<={27'b0,control};
     2: rd<=sync2[127:96];
     3: rd<=sync2[95:64];
     4: rd<=sync2[63:32];
     5: rd<=sync2[31:0];
     6: rd<={30'b0,d2[40],serial_fs};
     7: rd<=32'h30000003;
`ifdef UBA_DMA
     14: rd<=32'h42555331; // BUS1
`endif
     8: rd<=d2[31:0];
     9: rd<=d2[63:32];
     10: rd<=d2[95:64];
     11: rd<=d2[127:96];
     12: rd<=d2[159:128];
     13: rd<=d2[191:160];
`ifdef UBA_DMA
      16: rd<={29'd0,dma_ctrl};
      17: rd<=consumer;
      18: rd<=producer;
      19: rd<=finished;
      20: rd<=dma_status;
      21: rd<=lost;
      22: rd<=32'h444d4131;
      24: rd<=observed[31:0];
      25: rd<=observed[63:32];
      26: rd<=filtered[31:0];
      27: rd<=filtered[63:32];
      28: rd<=32'h46494c54; // FILT
      29: rd<={19'd0,filter_cfg[524:523],filter_cfg[10:0]};
`endif
     default: rd<=0;
    endcase
    else resp<=3;
   end
   ADDR: begin rd<=addr[2] ? q[63:32]:q[31:0]; state<=RESP; end
   RESP: if(wr ? bready:rready) begin
    if(!wr && remain!=0) remain<=remain-1; else state<=IDLE;
   end
   default: state<=IDLE;
  endcase
 end
endmodule
