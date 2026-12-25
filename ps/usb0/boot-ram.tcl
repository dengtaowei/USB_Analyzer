# XSCT 2020.2. Only after Linux has halted. Interrupt U-Boot and bootm 0x10000000.
set here [file dirname [file normalize [info script]]]
if {$argc==1 && [lindex $argv 0] eq "dma"} {
 cd [file normalize $here/../../build/dma]
 set bit analyzer.bit
} elseif {$argc==0} {
 cd [file normalize $here/../../build/usb0]
 set bit [file normalize $here/../../build/diag/analyzer.bit]
} else {error "usage: boot-ram.tcl ?dma?"}
foreach f [list $bit ps7_init.tcl u-boot.elf system.dtb image.ub] {
    if {![file isfile $f]} {error "Missing $f"}
}
source [file join $here ../../rtl/board/check_cable.tcl]
connect
after 1200
set chain [jtag targets]
puts $chain
check_cable $chain
targets -set -filter {name =~ "*Cortex-A9*#0"}
rst -system
after 1800
targets -set -filter {name =~ "*Cortex-A9*#0"}
catch {stop}
configparams force-mem-accesses 1
source ps7_init.tcl
ps7_init
targets -set -filter {name == "xc7z020"}
fpga -file $bit
targets -set -filter {name =~ "*Cortex-A9*#0"}
ps7_post_config
after 200
puts [mrd 0xf8000724]
puts [mrd 0xf8000770]
dow -data system.dtb 0x00100000
dow -data image.ub 0x10000000
dow u-boot.elf
puts [mrd 0x10000000]
puts [rrd pc]
con
after 400
disconnect
exit
