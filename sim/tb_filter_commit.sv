// ULPI -> encoder -> packet commit under irregular FIFO stalls.
// Export the actual HP-page word stream for the PS decoder tests.
module tb_filter_commit;
    bit clk=0,resetn=0,run=0,dir=0,nxt=0,stall=0;
    bit [7:0] din;
    wire [63:0] seen,enc,word,folded;
    wire [31:0] dropped,over;
    wire valid,active,slot_full,push,busy;
    reg [15:0] noise=16'hf821;
    wire full=stall || noise[2:0]==0 || noise[6:4]==7;
    integer output_fd, pos=0, terminals=0, spans=0;
    stream_encoder #(.FLUSH_BITS(14)) source(.rules(512'd0),.clk(clk),.resetn(resetn),
        .run(run),.test_mode(1'b0),.listen(1'b1),.dir(dir),.nxt(nxt),.din(din),
        .full(slot_full),.push(valid),.word(enc),.active(active),.dropped(dropped),.observed(seen));
    filter_commit gate(.fs(1'b0),.payload_hits(4'd0),.cfg(523'd3),.crc_ok(1'b0),.payload_end(112'd0),
        .clk(clk),.resetn(resetn),.active(active),.in_push(valid),
        .in_word(enc),.in_full(slot_full),.full(full),.push(push),.word(word),
        .busy(busy),.filtered(folded),.oversize(over));
    always #5 clk=!clk;
    always @(posedge clk) begin
        noise<={noise[14:0],noise[15]^noise[13]^noise[12]^noise[10]};
        if(push) begin
            if(full) $fatal(1,"write while full");
            $fdisplay(output_fd,"%016h",word);
            pos=(pos+1)%512;
            if(word[63:56]==8'hd2) spans=spans+1;
            if(word[63:56]==8'hff || word[63:56]==8'hf0) begin
                while(pos!=0) begin
                    $fdisplay(output_fd,"0000000000000000");
                    pos=(pos+1)%512;
                end
                if(word[63:56]==8'hff) terminals=terminals+1;
            end
        end
    end
    task idle(input integer n);
        repeat(n) begin @(negedge clk);dir=0;nxt=0; end
    endtask
    task beat(input [7:0] b);
        begin @(negedge clk);dir=1;nxt=1;din=b;end
    endtask
    task short_packet(input [23:0] raw,input integer n,input integer space);
        begin
            beat(0);
            for(integer j=0;j<n;j=j+1) beat(raw[8*j+:8]);
            idle(space-n-1);
        end
    endtask
    task lpm(input [7:0] response);
        begin
            short_packet(24'h381af0,3,20);
            short_packet(24'h9941c3,3,23);
            short_packet({16'd0,response},1,22);
        end
    endtask
    task stop_run;
        begin
            run=0;
            repeat(30000) begin
                idle(1);
                if(!active && !busy) begin idle(3); disable stop_run; end
            end
            $fatal(1,"timeout");
        end
    endtask
    integer total;
    initial begin
        output_fd=$fopen("idle-pages.hex","w");
        idle(5);resetn=1;run=1;idle(6);
        // SOF frames 0, 1, 1, 1. Last two merge with the next retained boundary.
        short_packet(24'h1000a5,3,7500);
        short_packet(24'he801a5,3,7500);
        short_packet(24'he801a5,3,7500);
        short_packet(24'he801a5,3,50);
        lpm(8'h96); lpm(8'h96); lpm(8'h96); lpm(8'hd2);
        // Bad extension checksum and standalone NYET must remain visible.
        short_packet(24'h381af0,3,20);
        short_packet(24'h9841c3,3,23);
        short_packet(24'h96,1,35);
        // Long packets, including one that crosses a DMA page.
        for(integer j=0;j<6;j=j+1) begin
            beat(0);beat(8'hc3);
            for(integer i=0;i<1026;i=i+1) beat(i[7:0]);
            idle(18);
        end
        // Lost packet after a blocked FIFO must produce a separate GAP.
        stall=1;
        for(integer j=0;j<22;j=j+1) short_packet(24'hd2,1,18);
        stall=0; idle(400);
        // End with a pending EXT: timeout or stop must retain it.
        short_packet(24'h381af0,3,10);
        stop_run();
        $display("RUN1 seen=%0d folded=%0d dropped=%0d spans=%0d",seen,folded,dropped,spans);
        if(seen!=48 || folded!=8 || dropped==0 || over!=0 || spans!=2 || terminals!=1)
            $fatal(1,"first run counters");
        $fclose(output_fd);
        output_fd=$fopen("idle-restart.hex","w");
        run=1;idle(8);
        lpm(8'h96);lpm(8'h96);
        stop_run();
        if(seen!=6 || folded!=3 || dropped!=0 || over!=0 || terminals!=2)
            $fatal(1,"restart or terminal interval");
        $fclose(output_fd);
        $display("FILTER COMMIT PASS");
        $finish;
    end
endmodule
