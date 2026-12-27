// Direct FS/HS link. This stage owns an undecided token exclusively, so
// the SOF/LPM policy never consumes a second copy of the same descriptor.
// Decisions correspond to the preceding SCAN, as in hs_idle_policy.
module transaction_match(
    input wire fs,clk,resetn,
    input wire [511:0] rules,
    input wire [3:0] payload_hits,
    output reg [2:0] trigger_id,
    input wire [1:0] poll_enable,
    input wire [6:0] device,
    input wire consider, fence, protect, free_slot,
    input wire [47:0] tick,
    input wire [23:0] current,
    input wire [15:0] size,
    input wire crc_ok,
    output wire bypass, break_idle,
    output reg used,
    output reg [1:0] count,
    output reg compact,compact_nak,
    // Held from the token through response SCAN and DECIDE.
    output reg [11:0] poll_key
);
    function automatic [4:0] crc5(input [10:0] value);
        integer i;
        reg [4:0] r;
        begin
            r=5'h1f;
            for(i=0;i<11;i=i+1)
                r=(r>>1)^((r[0]^value[i])?5'h14:5'h0);
            crc5=~r;
        end
    endfunction
    wire [7:0] pid=current[7:0];
    wire in_tok=pid==8'h69;
    wire addr_ok=device==0 || device==current[14:8];
    wire poll=addr_ok && ((poll_enable[0] && in_tok) || (!fs && poll_enable[1] && pid==8'hb4));
    wire candidate,rule_slice;
    wire [2:0] rule_trigger;
    reg after_split,pending,allow_nak,allow_data;
    reg [47:0] token_tick;
    wire [47:0] delta=tick-token_tick;
    wire start=free_slot && !after_split && !protect && size==3 &&
               (poll || candidate) &&
               crc5(current[18:8])==current[23:19];
    data_rules clauses(.clk(clk),.arm(consider && start && !pending),.rules(rules),
        .current(current),.size(size),.payload_hits(payload_hits),
        .candidate(candidate),.slice(rule_slice),.trigger_id(rule_trigger));
    wire data_pid=pid==8'hc3 || pid==8'h4b || pid==8'h87 || pid==8'h0f;
    wire valid_data=allow_data && data_pid && crc_ok && size>=3 && size<=1027;
    wire data_ok=valid_data && rule_slice;
    wire nak_ok=allow_nak && pid==8'h5a && size==1;
    import uba_contract::*;
    // Never truncate an out-of-range delay into the 8-bit pair field.
    wire timely=!protect && (fs ? (delta>=UBA_FS_TOK_MIN && delta<=UBA_FS_TOK_MAX)
                                : (delta>=UBA_HS_TOK_MIN && delta<=UBA_HS_TOK_MAX));
    wire hit=timely && (data_ok || nak_ok);
    assign bypass=pending || start;
    assign break_idle=pending && consider && !hit;
    always @(posedge clk) begin
        used<=0;
        compact<=0; compact_nak<=0; trigger_id<=0;
        count<=0;
        if(!resetn) begin
            pending<=0;
            after_split<=0; poll_key<=0;
        end else if(fence) begin
            used<=pending;
            count<=1;
            pending<=0;
        end else if(consider) begin
            after_split<=pid==8'h78;
            used<=bypass;
            pending<=start && !pending;
            if(pending) begin
                count<=2;
                compact<=hit;
                compact_nak<=hit && nak_ok;
                if(timely && valid_data) trigger_id<=rule_trigger;
            end else if(start) begin
                token_tick<=tick;
                allow_data<=candidate;
                allow_nak<=poll;
                poll_key<={pid==8'hb4,current[18:8]};
            end
        end
    end
endmodule
