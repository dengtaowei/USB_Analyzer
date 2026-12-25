// Direct packet replay vectors, including idle, turnaround and RXCMD cycles.
`timescale 1ns/1ps
module tb;
    bit clk=0, rst_n=0, listen=0, dir=0, nxt=0;
    bit [7:0] din;
    bit [63:0] ticks;
    wire valid,sop,eop,cmd_valid,meta_valid,error,partial;
    wire [7:0] data,pid;
    wire [63:0] packet_seq,start_tick;
    wire [15:0] wire_len;
    wire [3:0] hits;
    wire [3:0] enables=4'b0111;
    wire [103:0] keys={26'b0,26'h1000000,26'h0000300,26'h000004b};
    wire [103:0] masks={26'b0,26'h1000000,26'h0ffff00,26'h00000ff};
    capture_frontend dut(.*);
    always #5 clk = ~clk;
    integer fd, result, n, count=0;
    reg [2:0] drive;
    reg [7:0] byte_in;
    reg [63:0] time_in;
    always @(posedge clk) if (rst_n) begin
        if (valid) $fwrite(result,"%02x",data);
        if (eop) $fwrite(result," ");
        if (meta_valid) begin
            $fdisplay(result,"%0d %0d %02x %0d %0d %0d %x",packet_seq,start_tick,pid,wire_len,error,partial,hits);
            count=count+1;
        end
    end
    initial begin
        fd=$fopen("cycles.txt","r");
        result=$fopen("actual.txt","w");
        if (!fd || !result) $fatal(1,"vector file open failed");
        repeat(4) @(negedge clk);
        rst_n=1;
        while (!$feof(fd)) begin
            n=$fscanf(fd,"%h %h %h\n",drive,byte_in,time_in);
            if (n!=3) $fatal(1,"malformed vector");
            {listen,dir,nxt}=drive; din=byte_in; ticks=time_in;
            @(negedge clk);
        end
        listen=0; dir=0; nxt=0;
        repeat(4) @(negedge clk);
        $fclose(result);
        $display("CAPTURE PASS %0d packets",count);
        $finish;
    end
endmodule
