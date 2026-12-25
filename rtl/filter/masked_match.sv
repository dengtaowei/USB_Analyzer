// Protocol-independent, all-hit masked equality. Bit mask 1 means compare.
// Configuration must be stable for each valid sample.
module masked_match #(
    parameter integer WIDTH=26, RULES=4
)(
    input wire valid,
    input wire [WIDTH-1:0] fields,
    input wire [RULES-1:0] enables,
    input wire [WIDTH*RULES-1:0] keys, masks,
    output wire [RULES-1:0] hits
);
    genvar i;
    generate for (i=0; i<RULES; i=i+1) begin: rule
        assign hits[i] = valid && enables[i] &&
            (((fields ^ keys[i*WIDTH+:WIDTH]) & masks[i*WIDTH+:WIDTH]) == 0);
    end endgenerate
endmodule
