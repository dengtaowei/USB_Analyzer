# Run in a separate build directory. This checks the classifier only.
set root [file normalize [file join [file dirname [info script]] ..]]
read_verilog -sv [list $root/rtl/filter/uba_contract.sv $root/rtl/filter/hs_idle_policy.sv]
synth_design -top hs_idle_policy -part xc7z020clg400-2 -mode out_of_context
create_clock -name pclk -period 16.667 [get_ports clk]
report_utilization -file utilization.rpt
report_timing_summary -file timing.rpt
exit
