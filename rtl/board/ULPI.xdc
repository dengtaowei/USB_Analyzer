# NAV7020 original J4 to Waveshare #5770. Bank 13 = 3.3 V.
# Define port I/O delays in your design after accounting for board and connector delays.
set_property -dict {PACKAGE_PIN W8 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {ULPI_D0}]
set_property -dict {PACKAGE_PIN U9 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {ULPI_D1}]
set_property -dict {PACKAGE_PIN U10 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {ULPI_D2}]
set_property -dict {PACKAGE_PIN W6 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {ULPI_D3}]
set_property -dict {PACKAGE_PIN Y6 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {ULPI_D4}]
set_property -dict {PACKAGE_PIN Y9 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {ULPI_D5}]
set_property -dict {PACKAGE_PIN W10 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {ULPI_D6}]
set_property -dict {PACKAGE_PIN V11 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {ULPI_D7}]
set_property -dict {PACKAGE_PIN V6 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {ULPI_RESET}]
set_property -dict {PACKAGE_PIN Y7 IOSTANDARD LVCMOS33} [get_ports {ULPI_CLK}]
set_property -dict {PACKAGE_PIN Y8 IOSTANDARD LVCMOS33} [get_ports {ULPI_DIR}]
set_property -dict {PACKAGE_PIN W9 IOSTANDARD LVCMOS33} [get_ports {ULPI_NXT}]
set_property -dict {PACKAGE_PIN V10 IOSTANDARD LVCMOS33 DRIVE 8 SLEW SLOW} [get_ports {ULPI_STP}]
# DATA0 is TX_ENABLE during USB3300 3-pin entry/exit. Keep it inactive.
set_property PULLDOWN TRUE [get_ports ULPI_D0]
create_clock -name ulpi_clk -period 16.667 [get_ports ULPI_CLK]
