// Four independent direct IN/PING pipes inside a single contiguous idle span.
// Selection is registered in SCAN. Samples can only arrive in DECIDE after
// token CRC, response shape, direction and turnaround have all been checked.
module poll_summary(
    input wire clk,resetn,scan,add,advance,clear,
    input wire [11:0] key,
    input wire [47:0] tick,
    output reg room, output reg [2:0] used,
    output wire last, output reg [63:0] word
);
    reg [11:0] keys[0:3];
    reg [31:0] counts[0:3];
    reg [47:0] first_tick[0:3],last_tick[0:3];
    reg [27:0] shortest[0:3],longest[0:3];
    reg [3:0] cursor;
    wire [1:0] slot=cursor[3:2];
    wire [3:0] hits;
    genvar g;
    generate for(g=0;g<4;g=g+1) begin : lookup
        assign hits[g]=(used>g && keys[g]==key);
    end endgenerate
    reg [3:0] select;
    reg fresh;
    always @(posedge clk) begin
        if(!resetn || clear) begin
            cursor<=0; used<=0; room<=0; select<=0; fresh<=0;
        end else begin
            if(scan) begin
                select<=|hits ? hits : (4'b0001<<used);
                fresh<=!(|hits);
                room<=used<4 || |hits;
            end
            if(advance) cursor<=cursor+1'b1;
            if(add && fresh) used<=used+1'b1;
        end
    end
    generate for(g=0;g<4;g=g+1) begin : counters
        // All spans terminate at a one-second boundary or sooner.
        wire [27:0] interval=tick[27:0]-last_tick[g][27:0];
        always @(posedge clk) if(add && select[g]) begin
            last_tick[g]<=tick;
            if(fresh) begin
                counts[g]<=1;keys[g]<=key; first_tick[g]<=tick;
                shortest[g]<=0;longest[g]<=0;
            end else begin
                counts[g]<=counts[g]+1'b1;
                if(counts[g]==1 || interval<shortest[g]) shortest[g]<=interval;
                if(interval>longest[g])longest[g]<=interval;
            end
        end
    end endgenerate
    assign last=cursor[1:0]==3 && {1'b0,slot}+1'b1==used;
    always @* case(cursor[1:0])
        0: word={8'hda,12'd0,keys[slot],counts[slot]};
        1: word={8'hdb,8'd0,first_tick[slot]};
        2: word={8'hdc,8'd0,last_tick[slot]};
        3: word={8'hdd,shortest[slot],longest[slot]};
    endcase
endmodule
