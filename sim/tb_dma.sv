// Deliberately tiny ring. Address and data accept independently.
module tb_dma;
 bit clk=0,resetn=0,dir=0,nxt=0,run=0,full=0;
 reg [7:0] din=0;
 wire push,active;
 wire [63:0] word;
 wire [31:0] dropped;
 stream_encoder enc(.rules(512'd0),.clk(clk),.resetn(resetn),.dir(dir),.din(din),.nxt(nxt),
  .run(run),.listen(1'b1),.test_mode(1'b0),.full(full),.push(push),.active(active),
  .word(word),.dropped(dropped));
 always #5 clk=~clk;
 integer count=0;
 reg [63:0] result [0:31];
 always @(posedge clk) if(push) begin result[count]=word; count=count+1; end
 task send(input [7:0] d); begin @(negedge clk);dir=1;nxt=1;din=d;end endtask
 task idle; begin @(negedge clk);dir=0;nxt=0;end endtask
 bit start=0;
 initial begin
   repeat(4) idle(); resetn=1; run=1; repeat(4) idle();
   send(0);send('hc3);for(integer i=1;i<=9;i=i+1) send(i);
   idle();idle();
   send(0);send('hd2); idle();full=1; idle();full=0;idle();
   send(0);send('h5a);idle();idle();run=0;repeat(4) idle();
   if(count!=8 || dropped!=1 || result[0][7:0]!=8'hc3 || result[1]!=64'h0707060504030201 ||
      result[2]!=64'h4200000000000908 || result[4]!=64'he000000000000001 ||
      result[5][7:0]!=8'h5a || result[6][63:56]!=8'h40 || result[7][63:56]!=8'hff)
      $fatal(1,"packet framing or GAP count=%d losses=%d",count,dropped);
   start=1;
 end
 reg [31:0] consumed=0;
 wire [31:0] produced,finished,awaddr;
 wire [63:0] wdata;
 wire pop,blocked,fault,awvalid,wvalid,wlast,bready;
 integer inword=0,outword=0,addresses=0,beats=0;
 wire empty=!start || inword>=1537;
 wire [63:0] head=inword==1536 ? 64'hff00000000000000 : inword+1;
 bit awready=0,wready=0,bvalid=0,addr_ok=0,data_ok=0;
 bit [1:0] bresp=0;
 hp_writer #(.PAGE_BITS(1)) dut(.*);
 always @(negedge clk) begin
   awready=$urandom_range(0,1);
   wready=$urandom_range(0,1);
   bvalid=addr_ok && data_ok && $urandom_range(0,1);
 end
 always @(posedge clk) begin
   if(pop) inword<=inword+1;
   if(awvalid && awready) begin
      if(addr_ok || awaddr!=32'h38000000+128*(addresses%64)) $fatal(1,"bad AW");
      addr_ok<=1; addresses<=addresses+1;
   end
   if(wvalid && wready) begin
      if(data_ok || wlast!=(beats==15)) $fatal(1,"bad WLAST");
      if(wdata!==(outword>=2048 ? outword-2047 :
                  outword<1536 ? outword+1 : outword==1536 ? 64'hff00000000000000 : 64'b0))
        $fatal(1,"reordered beat %d",outword);
      if(wlast) data_ok<=1;
      beats<=(beats+1)%16; outword<=outword+1;
   end
   if(bready && bvalid) begin addr_ok<=0; data_ok<=0; end
 end
 initial begin
   wait(blocked); repeat(100) @(negedge clk);
   if(inword!=1024 || produced!=2 || finished) $fatal(1,"ring overwrite");
   consumed=2;
   wait(finished==1);
   if(fault || produced!=4 || outword!=2048) $fatal(1,"bad commit");
   @(negedge clk);consumed=4;inword=0;bresp=2;
   wait(fault); repeat(10) @(negedge clk);
   if(produced!=4 || pop || awvalid) $fatal(1,"committed failed write");
   $display("DMA PASS: packet tail, gap, independent stalls, wrap, pad, error");$finish;
 end
 initial #1000000 $fatal(1,"timeout");
endmodule
