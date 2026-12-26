# Exercise the synthesized watch core with the same interface and vectors as RTL.
set root [file normalize [file dirname [info script]]/..]
create_project -in_memory -part xc7z020clg400-2
read_verilog -sv [list $root/rtl/filter/uba_contract.sv $root/rtl/filter/watch_events.sv $root/rtl/filter/watch_step.sv $root/rtl/filter/watch_engine.sv]
synth_design -top watch_engine -part xc7z020clg400-2 -mode out_of_context
opt_design
write_verilog -force -mode funcsim post.v
exit
