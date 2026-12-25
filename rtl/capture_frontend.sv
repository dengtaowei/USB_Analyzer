// Portable capture slice. No PS7, no PHY writes, no USB TX, no storage policy.
module capture_frontend #(parameter integer RULES=4) (
    input wire clk, rst_n, listen, dir, nxt,
    input wire [7:0] din,
    input wire [63:0] ticks,
    input wire [RULES-1:0] enables,
    input wire [26*RULES-1:0] keys, masks,
    output wire valid, sop, eop, cmd_valid,
    output wire [7:0] data,
    output wire meta_valid, error, partial,
    output wire [63:0] packet_seq, start_tick,
    output wire [15:0] wire_len,
    output wire [7:0] pid,
    output wire [RULES-1:0] hits
);
    wire rx_error, aborted;
    ulpi_rx rx (.*);
    packet_meta meta (.*);
    masked_match #(.WIDTH(26),.RULES(RULES)) compare_rules (
        .valid(meta_valid),.fields({partial,error,wire_len,pid}),
        .enables(enables),.keys(keys),.masks(masks),.hits(hits)
    );
endmodule
