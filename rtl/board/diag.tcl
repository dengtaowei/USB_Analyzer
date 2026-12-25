set here [file dirname [file normalize [info script]]]
set dma [expr {$argc == 1 && [lindex $argv 0] eq "dma"}]
set out [file normalize $here/../../build/[expr {$dma ? "dma" : "diag"}]]
file mkdir $out
cd $out
set_param general.maxThreads 6
set d [file normalize $here/../dma]
set base [file normalize $here/../../build/[expr {$dma ? "dma" : "usb0"}]]
set ip $base/ps/nav_usb0.gen/sources_1/bd/system/ip/system_ps7_0
if {![file isfile $ip/synth/system_ps7_0.v]} {
 error "Run ps/usb0/ps_init.tcl in the matching mode first"
}
create_project -in_memory -part xc7z020clg400-2
read_verilog [list $ip/hdl/verilog/processing_system7_v5_5_processing_system7.v $ip/synth/system_ps7_0.v]
read_verilog [list $here/top.v $here/monitor_diag.v]
set_property XPM_LIBRARIES {XPM_CDC} [current_project]
read_verilog -sv $here/cdc_snapshot.sv
set options {}
if {$dma} {
 set_property XPM_LIBRARIES {XPM_FIFO XPM_MEMORY XPM_CDC} [current_project]
 read_verilog -sv [list $here/../frontend/ulpi_rx.sv $d/packet_encoder.sv $d/stream_encoder.sv $d/source_guard.sv $d/capture_stream.sv $d/hp_writer.sv $d/lane.sv $here/../filter/hs_idle_policy.sv $here/../filter/idle_commit.sv]
 set options [list -verilog_define UBA_DMA -include_dirs $d]
}
read_xdc $here/lab.xdc
read_xdc $here/ULPI.xdc
read_xdc $here/timing.xdc
synth_design -top usb_analyzer -part xc7z020clg400-2 {*}$options
set_max_delay 22.9 -datapath_only -from [get_ports ULPI_DIR] -to [get_ports {ULPI_D?}]
opt_design
place_design
phys_opt_design
route_design
report_timing_summary -file timing.rpt
report_drc -file drc.rpt
report_cdc -details -file cdc.rpt
report_bus_skew -file skew.rpt
report_utilization -hierarchical -file resources.rpt
write_checkpoint -force routed.dcp
foreach kind {min max} {
 set worst [get_timing_paths -delay_type $kind -max_paths 1]
 if {![llength $worst] || [get_property SLACK $worst] < 0} {error "Check $kind timing"}
}
write_bitstream -force analyzer.bit
exit
