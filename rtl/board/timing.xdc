# Microchip DS00001783D Table 6-2. Account for +/-0.6 ns skew and
# estimated 1.8 ns clock+return propagation. Verify with physical board.
set_property PULLDOWN TRUE [get_ports {ULPI_CLK ULPI_DIR ULPI_NXT}]
set_property SLEW FAST [get_ports {ULPI_D? ULPI_STP}]
set_input_delay -clock ulpi_clk -min 1.4 [get_ports {ULPI_DIR ULPI_NXT ULPI_D?}]
set_input_delay -clock ulpi_clk -max 5.6 [get_ports {ULPI_DIR ULPI_NXT ULPI_D?}]
set_output_delay -clock ulpi_clk -min 0 [get_ports {ULPI_D? ULPI_STP}]
set_output_delay -clock ulpi_clk -max 6.8 [get_ports {ULPI_D? ULPI_STP}]
# Keep the XPM per-cell handshake/data and FIFO constraints effective.
# Bound the other asynchronous crossings (heartbeat and lock synchronizers)
# without a clock-group exception that would override XPM max delays.
set sys_domain [get_clocks -include_generated_clocks sys_clk]
set phy_domain [get_clocks -include_generated_clocks ulpi_clk]
set_max_delay -datapath_only 13.0 -from $sys_domain -to $phy_domain
set_max_delay -datapath_only 13.0 -from $phy_domain -to $sys_domain
# The analyzer keeps the external RESET pin high impedance.
set_false_path -to [get_ports ULPI_RESET]
