// First byte is PID. wire_len excludes the separate EOP event, includes CRC.
module packet_meta (
    input wire clk, rst_n, valid, sop, eop, rx_error, aborted,
    input wire [7:0] data,
    input wire [63:0] ticks,
    output reg meta_valid,
    output reg [63:0] packet_seq, start_tick,
    output reg [15:0] wire_len,
    output reg [7:0] pid,
    output reg error, partial
);
    reg overflow;
    always @(posedge clk) begin
        if (!rst_n) begin
            packet_seq <= 0;
            meta_valid <= 0;
            start_tick <= 0;
            wire_len <= 0;
            pid <= 0;
            overflow <= 0;
            error <= 0;
            partial <= 0;
        end else begin
            meta_valid <= eop;
            if (sop) begin
                packet_seq <= packet_seq + 1'b1;
                start_tick <= ticks;
                pid <= data;
                wire_len <= 1;
                overflow <= 0;
            end else if (valid) begin
                if (&wire_len) overflow <= 1;
                else wire_len <= wire_len + 1'b1;
            end
            if (eop) begin
                error <= rx_error;
                partial <= aborted || overflow;
            end
        end
    end
endmodule
