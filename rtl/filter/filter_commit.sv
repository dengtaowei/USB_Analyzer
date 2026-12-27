// Optional post-encoder stage in the ULPI clock domain. The encoder reserves
// one slot at SOP, but only a tail or a discontinuity publishes the slot.
// No partial packet crosses the async FIFO. D0/D1/D2 describe one contiguous
// interval and are emitted before the next retained packet or control word.
module filter_commit #(parameter SECOND=60000000, TIMEOUT=120) (
    input wire fs,clk, resetn, active,
    input wire [524:0] cfg, input wire [3:0] payload_hits, input wire crc_ok, input wire [111:0] payload_end,
    input wire in_push, input wire [63:0] in_word, output wire in_full,
    input wire full, output wire push, output reg [63:0] word,
    output wire data_trigger, output wire [47:0] data_stamp,
    output reg busy, output reg [63:0] filtered, output reg [31:0] oversize
);
    localparam [3:0] SCAN=0, DECIDE=1, D0=2, D1=3, D2=4, FETCH=5, SEND=6, PAGE=7;
    localparam [3:0] P0=8,P1=9,P2=10,P3=11,P4=12,P5=13,MARK=14,POLL=15;
    reg [3:0] state;
    reg [3:0] wr, rd;
    reg [8:0] index, offset;
    reg [47:0] stamp [0:7];
    reg [23:0] bytes3 [0:7];
    reg [15:0] length [0:7];
    reg [8:0] last [0:7];
    reg [7:0] bad, boundary;
    reg [7:0] checked;
    reg [3:0] matches_at_end [0:7];
    wire [2:0] trigger_id;
    reg [2:0] mark_id;
    reg reported;
    reg [111:0] first14[0:7], last14[0:7];
    (* ram_style="block" *) reg [63:0] ram [0:4095];
    reg [63:0] q;
    reg [7:0] pid;
    reg [47:0] start_tick;
    reg [15:0] size;
    reg [25:0] second_tick;
    reg epoch_due, start_epoch, too_long, dirty, want_page;
    wire [7:0] tag=in_word[63:56];
    wire start=tag==8'h80, tail=tag[7:4]==4'h4;
    wire ctrl=tag==8'he0 || tag==8'hff;
    wire excessive=too_long || (tail && size+{13'd0,tag[2:0]}>2048);
    wire reject=tail && excessive;
    wire [2:0] wi=wr[2:0], ri=rd[2:0];
    assign in_full=(wr-rd)==4'd8;
    wire [8:0] at=(ctrl || reject) ? 0 : index;
    always @(posedge clk) begin
        if(in_push && tag!=8'hf0)
            ram[{wi,at}]<=reject ? 64'he000000000000001 : in_word;
        q<=ram[{ri,offset}];
    end

    wire [25:0] epoch_limit;
    wire rollover=second_tick==epoch_limit;
    // Epoch flags travel with the packet, even when the output is stalled.
    always @(posedge clk) begin
        if(!resetn) begin
            wr<=0; index<=0; size<=0; second_tick<=0; epoch_due<=0;
            oversize<=0; busy<=0; too_long<=0; start_epoch<=0;
        end else begin
            if(active) begin
                if(!busy) begin busy<=1; oversize<=0; end
                if(rollover) begin second_tick<=0; epoch_due<=1; end
                else second_tick<=second_tick+1'b1;
            end else begin second_tick<=0; epoch_due<=0; end
            if(push && word[63:56]==8'hff) busy<=0;
            if(in_push) begin
                if(start) begin
                    start_tick<=in_word[55:8]; pid<=in_word[7:0];
                    index<=1; size<=1; too_long<=0;
                    start_epoch<=epoch_due;
                    epoch_due<=rollover;
                end else if(tag==7) begin
                    if(index==1) first14[wi][55:0]<=in_word[55:0];
                    if(index==2) first14[wi][111:56]<=in_word[55:0];
                    if(size>2041) too_long<=1;
                    else begin size<=size+7; index<=index+1'b1; end
                end else if(tail || ctrl) begin
                    stamp[wi]<=start_tick;
                    checked[wi]<=crc_ok; matches_at_end[wi]<=payload_hits;
                    last14[wi]<=payload_end;
                    bytes3[wi]<={in_word[15:0],pid};
                    length[wi]<=size+{13'd0,tag[2:0]};
                    last[wi]<=at;
                    boundary[wi]<=start_epoch && !ctrl;
                    bad[wi]<=ctrl || reject || tag[3];
                    if(reject && !(&oversize)) oversize<=oversize+1'b1;
                    index<=0; wr<=wr+1'b1; too_long<=0;
                end
            end
        end
    end

    reg [1:0] held, remaining;
    reg [7:0] age;
    reg fenced;
    wire [3:0] scan_ptr=rd+{2'b0,held};
    wire [2:0] si=scan_ptr[2:0];
    wire available=scan_ptr!=wr;
    // A long DATA response can take over 1000 clocks to finish.
    // At FS a token may still be waiting for the next PID after 120 ticks.
    // Once its SOP arrives index!=0 protects the entire slow packet.
    wire timeout=held!=0 && !available && index==0 &&
                 (fs ? age>=uba_contract::UBA_FS_TOK_MAX : age>=TIMEOUT);
    wire split_epoch=available && boundary[si] && !fenced;
    wire fence=state==SCAN && (split_epoch || timeout);
    wire consider=state==SCAN && available && !split_epoch;
    wire [1:0] count,action;
    wire [11:0] poll_key;
    wire compact_nak,summary_candidate;
    capture_policy #(.SECOND(SECOND)) policy(.fs(fs),.clk(clk),.resetn(resetn),.cfg(cfg),
        .epoch_limit(epoch_limit),.poll_key(poll_key),.compact_nak(compact_nak),
        .summary_candidate(summary_candidate),
        .consider(consider),.fence(fence),.free_slot(held==0),.protect(bad[si]),
        .tick(stamp[si]),.current(bytes3[si]),.size(length[si]),
        .payload_hits(matches_at_end[si]),.trigger_id(trigger_id),
        .crc_ok(checked[si]),
        .count(count),.action(action));

    assign data_trigger=state==DECIDE && count!=0 && action==0 && trigger_id!=0 && !reported;
    assign data_stamp=stamp[ri];
    reg [47:0] first_tick, last_tick;
    reg [27:0] sof, lpm;
    wire [2:0] pipes;
    wire span=(|sof) || (|lpm) || (|pipes);
    reg compact;
    wire [2:0] second=ri+3'd1;
    wire [7:0] delay_ticks=stamp[second][7:0]-stamp[ri][7:0];
    reg short_pair;
    wire poll_room,poll_last;
    wire [63:0] poll_word;
    // Resource pressure falls back to the ordinary lossless pair encoding.
    wire add_poll=state==DECIDE && summary_candidate && poll_room;
    wire [3:0] resume_state=compact ? P0 : mark_id!=0 ? MARK : remaining!=0 ? FETCH : SCAN;
    // A solitary poll would grow if summarized. Emit the original D3/D4 pair.
    reg single_poll;
    reg [23:0] single_token;
    reg [7:0] single_delay;
    wire lone=single_poll && !(|sof) && !(|lpm);
    wire clear_polls=push && ((state==POLL && poll_last) || (state==D1 && lone));
    poll_summary polls(.clk(clk),.resetn(resetn),.scan(state==SCAN),.add(add_poll),
        .advance(state==POLL && push),.clear(clear_polls),.key(poll_key),
        .tick(stamp[ri]),.room(poll_room),.used(pipes),.last(poll_last),.word(poll_word));
    always @(posedge clk) begin
        if(!resetn || clear_polls) single_poll<=0;
        else if(add_poll) begin
            single_poll<=!span;
            single_token<=bytes3[ri];single_delay<=delay_ticks;
        end
    end
    assign push=!full && (state==D0 || state==D1 || state==D2 || state==SEND || state==PAGE || state>=P0);
    always @* begin
        case(state)
            D0: word=lone ? {8'hd3,8'b0,first_tick} : {8'hd0,5'd0,pipes,first_tick};
            D1: word=lone ? {8'hd4,16'd1,single_delay,8'h5a,single_token} : {8'hd1,8'b0,last_tick};
            POLL: word=poll_word;
            D2: word={8'hd2,sof,lpm};
            MARK: word={8'hd9,5'd0,mark_id,stamp[ri]};
            P0: word={8'hd3,8'b0,stamp[ri]};
            P1: word={8'hd4,length[second],delay_ticks,bytes3[second][7:0],bytes3[ri]};
            P2: word={8'hd5,first14[second][55:0]};
            P3: word={8'hd6,first14[second][111:56]};
            P4: word={8'hd7,last14[second][55:0]};
            P5: word={8'hd8,last14[second][111:56]};
            PAGE: word=64'hf000000000000000;
            default: word=q;
        endcase
    end

    always @(posedge clk) begin
        if(!resetn) begin
            state<=SCAN; held<=0; remaining<=0; rd<=0; offset<=0;
            filtered<=0; sof<=0; lpm<=0; fenced<=0; age<=0;
            dirty<=0; want_page<=0;
            compact<=0; short_pair<=0; mark_id<=0; reported<=0;
        end else begin
            if(active && !busy) begin filtered<=0; reported<=0; end
            if(in_push && tag==8'hf0 && dirty) want_page<=1;
            if(push) begin
                dirty<=word[63:56]!=8'hff && state!=PAGE;
                if(state==PAGE || word[63:56]==8'hff) want_page<=0;
            end
            case(state)
                SCAN: begin
                    if(consider || fence) begin
                        state<=DECIDE; age<=0;
                        fenced<=split_epoch;
                    end else if(epoch_due && !available && held==0 && span) begin
                        // Publish the final idle interval even if the bus went quiet.
                        state<=D0;
                    end else if(want_page) state<=PAGE;
                    else if(held!=0 && !(&age)) age<=age+1'b1;
                end
                DECIDE: begin
                    if(count==0) begin
                        // A valid undecided prefix consumes one descriptor.
                        // An empty fence consumes none.
                        if(!fenced) held<=held+1'b1;
                        state<=(fenced && span) ? D0 : SCAN;
                    end else if(add_poll) begin
                        if(!span) first_tick<=stamp[ri];
                        last_tick<=stamp[second];
                        filtered<=filtered+2;
                        rd<=rd+2; held<=0; state<=SCAN;
                    end else if(action==3) begin
                        remaining<=0; held<=0; compact<=1; short_pair<=compact_nak;
                        state<=span ? D0 : P0;
                    end else if(action!=0) begin
                        if(!span) first_tick<=stamp[ri];
                        last_tick<=stamp[si];
                        if(action==1) sof<=sof+1'b1;
                        else lpm<=lpm+1'b1;
                        filtered<=filtered+count;
                        rd<=rd+count; held<=0; state<=SCAN;
                    end else begin
                        remaining<=count; held<=0;
                        if(trigger_id!=0 && !reported) begin
                            mark_id<=trigger_id;
                            state<=span ? D0 : MARK;
                        end else state<=span ? D0 : FETCH;
                    end
                end
                D0: if(push) state<=D1;
                D1: if(push) begin
                    if(lone) begin filtered<=filtered-2;state<=resume_state;end
                    else state<=D2;
                end
                POLL: if(push && poll_last) state<=resume_state;
                D2: if(push) begin
                    sof<=0; lpm<=0;
                    state<=pipes!=0 ? POLL : resume_state;
                end
                MARK: if(push) begin
                    reported<=1; mark_id<=0; state<=FETCH;
                end
                P0,P1,P2,P3,P4,P5: if(push) begin
                    if((state==P1 && short_pair) || state==P5) begin
                        rd<=rd+2; compact<=0; state<=SCAN;
                    end else state<=state+1'b1;
                end
                FETCH: state<=SEND;
                SEND: if(push) begin
                    if(offset==last[ri]) begin
                        rd<=rd+1'b1; offset<=0; remaining<=remaining-1'b1;
                        state<=remaining==1 ? SCAN : FETCH;
                    end else begin offset<=offset+1'b1; state<=FETCH; end
                end
                PAGE: if(push) state<=SCAN;
                default: state<=SCAN;
            endcase
        end
    end
endmodule
