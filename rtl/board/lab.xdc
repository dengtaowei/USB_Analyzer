set_property -dict {PACKAGE_PIN U18 IOSTANDARD LVCMOS33} [get_ports sys_clk]
set_property -dict {PACKAGE_PIN E18 IOSTANDARD LVCMOS33} [get_ports scl]
set_property -dict {PACKAGE_PIN F17 IOSTANDARD LVCMOS33} [get_ports sda]
create_clock -name sys_clk -period 20 [get_ports sys_clk]
