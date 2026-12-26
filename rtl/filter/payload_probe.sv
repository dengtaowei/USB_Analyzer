// Parallel, source-neutral masked windows. Retire each byte two beats late
// so CRC16 never satisfies even a partial-byte mask. Offset zero follows PID.
// Unseen masked bytes stay unmatched. No backpressure or packet RAM reads.
module payload_probe(
    input wire clk,valid,sop,
    input wire [7:0] data,
    input wire [511:0] rules,
    output wire [3:0] matched
);
    reg [15:0] delayed;
    reg [10:0] pos;
    always @(posedge clk) begin
        if(sop) pos<=0;
        else if(valid) begin
            delayed<={data,delayed[15:8]};
            if(!(&pos)) pos<=pos+1'b1;
        end
    end
    genvar i,j;
    generate for(i=0;i<4;i=i+1) begin: slot
        wire [127:0] r=rules[i*128+:128];
        reg [3:0] passed;
        for(j=0;j<4;j=j+1) begin: lane
            wire [7:0] mask=r[96+j*8+:8], value=r[64+j*8+:8];
            localparam [10:0] DELAY=j+2;
            wire [10:0] target={1'b0,r[63:54]}+DELAY;
            always @(posedge clk) begin
                if(sop) passed[j]<=mask==0;
                else if(valid && pos==target)
                    passed[j]<=((delayed[7:0]^value)&mask)==0;
            end
        end
        assign matched[i]=&passed;
    end endgenerate
endmodule
