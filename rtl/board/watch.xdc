# Navigator ATK module UART pair. Output defaults to Hi-Z.
set_property -dict {PACKAGE_PIN T19 IOSTANDARD LVCMOS33 PULLDOWN TRUE} [get_ports WATCH_IN]
set_property -dict {PACKAGE_PIN J15 IOSTANDARD LVCMOS33 DRIVE 4 SLEW SLOW} [get_ports WATCH_OUT]
set_false_path -from [get_ports WATCH_IN]
set_false_path -to [get_ports WATCH_OUT]
