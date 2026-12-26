// Four ordered FILTER clauses. Match the token portion once, then combine
// it with the adjacent DATA descriptor. The transaction owner checks
// CRC, speed, adjacency, token eligibility and timing for all clauses.
module data_rules(
    input wire clk,arm,
    input wire [511:0] rules,
    input wire [23:0] current,
    input wire [15:0] size,
    input wire [3:0] payload_hits,
    output wire candidate,
    output wire slice,
    output wire [2:0] trigger_id
);
    wire [7:0] pid=current[7:0];
    wire [6:0] addr=current[14:8];
    wire [3:0] ep=current[18:15];
    wire [3:0] token_hit, response_hit;
    wire [3:0] id={pid==8'h0f,pid==8'h87,pid==8'h4b,pid==8'hc3};
    reg [3:0] armed;
    always @(posedge clk) if(arm) armed<=token_hit;
    genvar i;
    generate for(i=0;i<4;i=i+1) begin: clause
        wire [127:0] r=rules[128*i+:128];
        wire [1:0] action=r[30:29];
        wire setup=r[31];
        wire direction=setup ? (pid==8'h2d && ep==0) :
                ((pid==8'h69 && r[23]) || (pid==8'he1 && r[24]));
        assign token_hit[i]=action!=0 && r[ep] && direction &&
            (r[22:16]==0 || r[22:16]==addr) &&
            (action!=2 || (addr!=0 && ep!=0 && !setup));
        assign response_hit[i]=armed[i] && payload_hits[i] && |(r[28:25]&id) &&
            size>=({5'd0,r[42:32]}+16'd3) && size<=({5'd0,r[53:43]}+16'd3) &&
            (!setup || (size==11 && pid==8'hc3)) && (action!=2 || size>=67);
    end endgenerate
    assign candidate=|token_hit;
    wire [2:0] winner=response_hit[0] ? 1 : response_hit[1] ? 2 :
                      response_hit[2] ? 3 : response_hit[3] ? 4 : 0;
    wire [1:0] action=response_hit[0] ? rules[30:29] : response_hit[1] ? rules[158:157] :
                      response_hit[2] ? rules[286:285] : response_hit[3] ? rules[414:413] : 0;
    assign slice=action==2;
    assign trigger_id=action==3 ? winner : 0;
endmodule
