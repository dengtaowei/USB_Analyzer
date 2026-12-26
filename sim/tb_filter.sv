// File-driven full ULPI path. Each line is delay from prior SOP, byte count,
// RX-error and the raw bytes. Output is the exact, padded HP page stream.
module tb_filter;
    bit fs=0,clk=0,resetn=0,run=0,dir=0,nxt=0;
    bit [7:0] din;
    reg [522:0] cfg;
    wire [63:0] seen,enc,word,folded;
    wire [31:0] dropped,over;
    wire valid,active,slot_full,push,busy,crc_ok;
    wire [111:0] payload_end;
 wire [3:0] payload_hits;
    reg [15:0] noise=16'hf821;
    wire full=noise[2:0]==0 || noise[6:4]==7;
    integer fd,outfd,pos=0;
    stream_encoder source(.clk(clk),.resetn(resetn),.run(run),.test_mode(1'b0),
        .rules(cfg[522:11]),.payload_hits(payload_hits),
        .listen(1'b1),.dir(dir),.nxt(nxt),.din(din),.crc_ok(crc_ok),.payload_end(payload_end),
        .full(slot_full),.push(valid),.word(enc),.active(active),.dropped(dropped),.observed(seen));
    filter_commit gate(.fs(fs),.payload_hits(payload_hits),.cfg(cfg),.crc_ok(crc_ok),.payload_end(payload_end),
        .clk(clk),.resetn(resetn),.active(active),.in_push(valid),
        .in_word(enc),.in_full(slot_full),.full(full),.push(push),.word(word),
        .busy(busy),.filtered(folded),.oversize(over));
    always #5 clk=!clk;
    always @(posedge clk) begin
        noise<={noise[14:0],noise[15]^noise[13]^noise[12]^noise[10]};
        if(push) begin
            $fdisplay(outfd,"%016h",word);
            pos=(pos+1)%512;
            if(word[63:56]==8'hff || word[63:56]==8'hf0)
                while(pos!=0) begin
                    $fdisplay(outfd,"0000000000000000");pos=(pos+1)%512;
                end
        end
    end
    integer rc,delay_ticks,n,j,err,prev=0,packets=0;
    reg [7:0] val;
    initial begin
        fd=$fopen("stim.txt","r"); outfd=$fopen("pages.txt","w");
        if(!fd || !outfd || $fscanf(fd,"%h %d",cfg,fs)!=2) $fatal(1,"input");
        repeat(5) @(negedge clk);
        resetn=1;run=1;
        while($fscanf(fd,"%d %d %d",delay_ticks,n,err)==3) begin
            if(delay_ticks-prev<2) $fatal(1,"overlap");
            repeat(delay_ticks-prev) @(negedge clk);
            dir=1;nxt=1;din=0;
            for(j=0;j<n;j=j+1) begin
                if($fscanf(fd,"%h",val)!=1) $fatal(1,"byte");
                @(negedge clk); din=val;nxt=1;
                if(fs) begin
                    repeat(39) begin @(negedge clk);nxt=0;din=8'h10;end
                end
            end
            if(err) begin @(negedge clk);nxt=0;din=8'h30; end
            @(negedge clk);dir=0;nxt=0;din=0;
            prev=n*(fs ? 40 : 1)+1+err;packets=packets+1;
        end
        repeat(5) @(negedge clk);
        run=0;
        repeat(5000) @(negedge clk);
        if(active || busy || seen!=packets || dropped || over) $fatal(1,"drain");
        $fclose(outfd);
        $display("FILTER PASS seen=%d folded=%d",seen,folded);
        $finish;
    end
endmodule
