# Out-of-context synthesis only. No pin mapping, bitstream or programming.
set root [file normalize [file join [file dirname [info script]] ..]]
set f [open [file join $root rtl files.f] r]
while {[gets $f src] >= 0} {
    if {[string length [string trim $src]]} { read_verilog -sv [file join $root $src] }
}
close $f
synth_design -top capture_frontend -part xc7z020clg400-2 -mode out_of_context
create_clock -name ulpi -period 16.667 [get_ports clk]
report_utilization -file utilization.rpt
report_timing_summary -file timing.rpt
exit
