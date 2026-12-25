// Optional post-encoder stage in the ULPI clock domain. The encoder reserves
// one slot at SOP, but only a tail or a discontinuity publishes the slot.
// No partial packet crosses the async FIFO. D0/D1/D2 describe one contiguous
// interval and are emitted before the next retained packet or control word.
module idle_commit #(parameter SECOND=60000000, TIMEOUT=120) (
    input wire clk, resetn, active,
    input wire in_push, input wire [63:0] in_word, output wire in_full,
    input wire full, output wire push, output reg [63:0] word,
    output reg busy, output reg [63:0] filtered, output reg [31:0] oversize
);
    localparam [3:0] SCAN=0, DECIDE=1, D0=2, D1=3, D2=4, FETCH=5, SEND=6, PAGE=7;
    reg [3:0] state;
    reg [3:0] wr, rd;
    reg [8:0] index, offset;
    reg [47:0] stamp [0:7];
    reg [23:0] bytes3 [0:7];
    reg [15:0] length [0:7];
    reg [8:0] last [0:7];
    reg [7:0] bad, boundary;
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

    // Epoch flags travel with the packet, even when the output is stalled.
    always @(posedge clk) begin
        if(!resetn) begin
            wr<=0; index<=0; size<=0; second_tick<=0; epoch_due<=0;
            oversize<=0; busy<=0; too_long<=0; start_epoch<=0;
        end else begin
            if(active) begin
                if(!busy) begin busy<=1; oversize<=0; end
                if(second_tick==SECOND-1) begin second_tick<=0; epoch_due<=1; end
                else second_tick<=second_tick+1'b1;
            end else begin second_tick<=0; epoch_due<=0; end
            if(push && word[63:56]==8'hff) busy<=0;
            if(in_push) begin
                if(start) begin
                    start_tick<=in_word[55:8]; pid<=in_word[7:0];
                    index<=1; size<=1; too_long<=0;
                    start_epoch<=epoch_due;
                    epoch_due<=second_tick==SECOND-1;
                end else if(tag==7) begin
                    if(size>2041) too_long<=1;
                    else begin size<=size+7; index<=index+1'b1; end
                end else if(tail || ctrl) begin
                    stamp[wi]<=start_tick;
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
    wire timeout=held!=0 && !available && age>=TIMEOUT;
    wire split_epoch=available && boundary[si] && !fenced;
    wire fence=state==SCAN && (split_epoch || timeout);
    wire consider=state==SCAN && available && !split_epoch;
    wire [1:0] count,action;
    hs_idle_policy policy(.clk(clk),.rst_n(resetn),.enable(2'b11),
        .valid(consider),.fence(fence),.protect(bad[si]),
        .tick(stamp[si]),.wire_len(length[si]),.prefix(bytes3[si]),
        .count(count),.action(action));

    reg [47:0] first_tick, last_tick;
    reg [27:0] sof, lpm;
    wire span=(|sof) || (|lpm);
    assign push=!full && (state==D0 || state==D1 || state==D2 || state==SEND || state==PAGE);
    always @* begin
        case(state)
            D0: word={8'hd0,8'b0,first_tick};
            D1: word={8'hd1,8'b0,last_tick};
            D2: word={8'hd2,sof,lpm};
            PAGE: word=64'hf000000000000000;
            default: word=q;
        endcase
    end

    always @(posedge clk) begin
        if(!resetn) begin
            state<=SCAN; held<=0; remaining<=0; rd<=0; offset<=0;
            filtered<=0; sof<=0; lpm<=0; fenced<=0; age<=0;
            dirty<=0; want_page<=0;
        end else begin
            if(active && !busy) filtered<=0;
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
                    end else if(action!=0) begin
                        if(!span) first_tick<=stamp[ri];
                        last_tick<=stamp[si];
                        if(action==1) sof<=sof+1'b1;
                        else lpm<=lpm+1'b1;
                        filtered<=filtered+count;
                        rd<=rd+count; held<=0; state<=SCAN;
                    end else begin
                        remaining<=count; held<=0;
                        state<=span ? D0 : FETCH;
                    end
                end
                D0: if(push) state<=D1;
                D1: if(push) state<=D2;
                D2: if(push) begin
                    sof<=0; lpm<=0;
                    state<=remaining!=0 ? FETCH : SCAN;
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
