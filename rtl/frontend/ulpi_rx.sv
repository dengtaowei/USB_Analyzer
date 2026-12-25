// RX path only. PHY configuration and clock qualification live in the board wrapper.
// All inputs are in the ULPI clock domain. No backpressure on the pins.
module ulpi_rx (
    input wire clk, rst_n, listen, dir, nxt,
    input wire [7:0] din,
    output wire valid, sop, eop, rx_error, aborted,
    output wire [7:0] data,
    output wire cmd_valid
);
    reg prev_dir, in_packet, error_seen;
    wire stable_dir = listen && dir && prev_dir;
    assign cmd_valid = stable_dir && !nxt;
    assign valid = stable_dir && nxt;
    assign data = din;
    assign sop = valid && !in_packet;
    assign aborted = in_packet && !listen;
    assign eop = in_packet && (!listen || !dir || (cmd_valid && !din[4]));
    assign rx_error = error_seen || (cmd_valid && in_packet && din[5:4] == 2'b11);

    always @(posedge clk) begin
        if (!rst_n) begin
            prev_dir <= 0;
            in_packet <= 0;
            error_seen <= 0;
        end else begin
            prev_dir <= listen && dir;
            if (eop || !listen) begin
                in_packet <= 0;
                error_seen <= 0;
            end else if (sop) begin
                in_packet <= 1;
                error_seen <= 0;
            end else if (rx_error) error_seen <= 1;
        end
    end
endmodule
