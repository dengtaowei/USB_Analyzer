# PL only. Stop the previous probe and disconnect both J4 ports first.
set image [file normalize [file dirname [info script]]/../../build/diag/analyzer.bit]
if {![file isfile $image]} {error "Build the diagnostic probe first"}
source [file join [file dirname [info script]] ../../rtl/board/check_cable.tcl]
connect
after 1200
set chain [jtag targets]
check_cable $chain
targets -set -filter {name == "xc7z020"}
fpga -file $image
puts "Diagnostic probe loaded"
disconnect
exit
