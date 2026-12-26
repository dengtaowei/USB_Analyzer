// Ordered metadata decisions for a direct FS/HS link, 60 MHz timestamps.
// This module does not own packet RAM. Reserve room for all undecided packets.
// Fence before changing enable, at each summary boundary, on discontinuity,
// pending timeout and before finishing. A fence releases all pending packets.
// Release the oldest 'count' descriptors together. KEEP is always the fallback.
module hs_idle_policy (
    input wire fs,clk, rst_n,
    input wire [1:0] enable,       // bit 0 SOF, bit 1 repeated LPM-NYET
    input wire fence, valid, protect, // protect includes RX error, incomplete
    input wire [47:0] tick,        // SOP tick, not the descriptor arrival time
    input wire [15:0] wire_len,    // includes PID and CRC
    input wire [23:0] prefix,      // low byte arrives first
    output reg [1:0] count,        // 0 = no release this beat
    output reg [1:0] action        // 0 full, 1 summarize SOF, 2 summarize triple
);
    localparam [1:0] RETAIN=0, SOF=1, LPM_NYET=2;
    function automatic [4:0] crc5(input [10:0] value);
        integer i;
        reg [4:0] state;
        begin
            state=5'h1f;
            for (i=0;i<11;i=i+1)
                state=(state>>1) ^ ((state[0]^value[i]) ? 5'h14 : 5'h00);
            crc5=~state;
        end
    endfunction

    wire [7:0] pid=prefix[7:0];
    wire [10:0] field_bits=prefix[18:8];
    wire token_ok=wire_len==3 && crc5(field_bits)==prefix[23:19];
    reg have_sof, locked, have_key;
    reg [47:0] sof_tick, last_tick;
    reg [10:0] frame;
    reg [2:0] phase;
    reg [1:0] pending;
    reg [17:0] key, candidate; // attributes, device address
    wire [47:0] spacing=tick-sof_tick;
    wire [47:0] delta=tick-last_tick;
    import uba_contract::*;
    wire regular=have_sof && (fs ? (spacing>=UBA_FS_SOF-64 && spacing<=UBA_FS_SOF+64)
                                 : (spacing>=UBA_HS_SOF-32 && spacing<=UBA_HS_SOF+32));
    wire next_frame=field_bits==(frame+11'd1);
    wire aligned=(fs || phase==7) ? next_frame : field_bits==frame;

    task automatic clear_context;
        begin
            have_sof<=0;
            locked<=0;
            have_key<=0;
            pending<=0;
        end
    endtask

    always @(posedge clk) begin
        count<=0;
        action<=RETAIN;
        if (!rst_n) begin
            clear_context();
        end else if (fence || (valid && (protect || enable==0))) begin
            count<=pending+{1'b0,valid};
            clear_context();
        end else if (valid) begin
            last_tick<=tick;
            if (pending!=0) begin
                if (pending==1 && pid==8'hc3 && token_ok &&
                    (field_bits & 11'h60f)==1 && delta>=16 && delta<=32) begin
                    candidate[17:7]<=field_bits;
                    pending<=2;
                end else if (pending==2 && pid==8'h96 && wire_len==1 &&
                             delta>=16 && delta<=36) begin
                    count<=3;
                    if (enable[1] && have_key && candidate==key) action<=LPM_NYET;
                    key<=candidate;
                    have_key<=1;
                    pending<=0;
                end else begin
                    count<=pending+1'b1;
                    clear_context();
                end
            end else if (!fs && pid==8'hf0) begin
                if (token_ok && field_bits>0 && field_bits<128) begin
                    candidate[6:0]<=field_bits[6:0];
                    pending<=1;
                end else begin
                    count<=1;
                    clear_context();
                end
            end else if (enable[0] && pid==8'ha5) begin
                count<=1;
                if (!token_ok) begin
                    clear_context();
                end else begin
                    frame<=field_bits;
                    sof_tick<=tick;
                    have_sof<=1;
                    if (regular && !locked && next_frame) begin
                        phase<=0;
                        locked<=1;
                    end else if (regular && locked && aligned) begin
                        phase<=phase+1'b1;
                        action<=SOF;
                    end else begin
                        locked<=0;
                        have_key<=0;
                    end
                end
            end else count<=1;
        end
    end
endmodule
