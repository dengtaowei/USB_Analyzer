// One SCAN in, one registered decision out in the following DECIDE cycle.
// count=0 holds a prefix. Actions: 0 retain, 1 SOF, 2 LPM, 3 compact pair.
// Only this module interprets the frozen FILTER bank and arbitrates policies.
// The queue retains all bytes and owns commit, backpressure and accounting.
module capture_policy #(parameter SECOND=60000000) (
    input wire fs,clk,resetn,
    input wire [524:0] cfg,
    input wire [3:0] payload_hits,
    output wire [2:0] trigger_id,
    input wire consider,fence,free_slot,protect,
    input wire [47:0] tick,
    input wire [23:0] current,
    input wire [15:0] size,
    input wire crc_ok,
    output wire [1:0] count,action,
    output wire [25:0] epoch_limit,
    output wire [11:0] poll_key,
    output wire compact_nak,summary_candidate
);
    wire [1:0] period=cfg[524:523];
    assign epoch_limit=period==1 ? SECOND/100-1 : period==2 ? SECOND/10-1 : SECOND-1;
    // Keep EP0 and address-zero polling lossless even with summary enabled.
    assign summary_candidate=compact_nak && (|period) && (|poll_key[10:7]) && (|poll_key[6:0]);
    wire [1:0] pair_count,idle_count,idle_action;
    wire bypass,break_idle,used_pair,match_pair;
    assign count=used_pair ? pair_count : idle_count;
    assign action=used_pair ? (match_pair ? 2'd3 : 2'd0) : idle_action;

    transaction_match matcher(.fs(fs),.clk(clk),.resetn(resetn),
        .rules(cfg[522:11]),.payload_hits(payload_hits),.trigger_id(trigger_id),
        .poll_enable(cfg[3:2]),.device(cfg[10:4]),
        .consider(consider),.fence(fence),.free_slot(free_slot),.protect(protect),
        .tick(tick),.current(current),.size(size),.crc_ok(crc_ok),
        .bypass(bypass),.break_idle(break_idle),.used(used_pair),
        .count(pair_count),.compact(match_pair),
        .compact_nak(compact_nak),.poll_key(poll_key));

    hs_idle_policy idle(.fs(fs),.clk(clk),.rst_n(resetn),.enable(cfg[1:0]),
        .valid(consider && !bypass),.fence(fence || break_idle),.protect(protect),
        .tick(tick),.wire_len(size),.prefix(current),
        .count(idle_count),.action(idle_action));
endmodule
