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
 read_verilog -sv [list $here/../filter/uba_contract.sv $here/../filter/watch_events.sv $here/../filter/watch_step.sv $here/../filter/watch_engine.sv]
 read_verilog -sv [list $here/../frontend/bus_monitor.sv $d/bus_queue.sv $here/../frontend/fs_serial_rx.sv $here/../frontend/ulpi_rx.sv $d/packet_encoder.sv $here/../filter/payload_probe.sv $here/../filter/usb_data_evidence.sv $d/stream_encoder.sv $d/source_guard.sv $d/watch_commit.sv $d/capture_stream.sv $d/hp_writer.sv $d/lane.sv $here/../filter/hs_idle_policy.sv $here/../filter/data_rules.sv $here/../filter/transaction_match.sv $here/../filter/capture_policy.sv $here/../filter/poll_summary.sv $here/../filter/filter_commit.sv]
 set options [list -verilog_define UBA_DMA -include_dirs $d]
}
if {$dma} {read_xdc $here/watch.xdc}
read_xdc $here/lab.xdc
read_xdc $here/ULPI.xdc
read_xdc $here/timing.xdc
synth_design -top usb_analyzer -part xc7z020clg400-2 {*}$options
set_max_delay 22.9 -datapath_only -from [get_ports ULPI_DIR] -to [get_ports {ULPI_D?}]
opt_design
place_design
phys_opt_design
route_design
# The packet RAM address path is placement-sensitive. Give routed setup
# violations a physical optimization pass, then enforce both original checks.
if {$dma} {
 set path [get_timing_paths -delay_type max -max_paths 1]
 if {[llength $path] && [get_property SLACK $path] < 0} {
  phys_opt_design -directive AggressiveExplore
 }
}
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
