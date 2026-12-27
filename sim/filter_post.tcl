# A separately synthesized stage catches discrepancies hidden by RTL-only tests.
set root [file normalize [file dirname [info script]]/..]
create_project -in_memory -part xc7z020clg400-2
read_verilog -sv [list $root/rtl/filter/uba_contract.sv $root/rtl/filter/hs_idle_policy.sv $root/rtl/filter/data_rules.sv $root/rtl/filter/transaction_match.sv $root/rtl/filter/capture_policy.sv $root/rtl/filter/poll_summary.sv $root/rtl/filter/filter_commit.sv]
synth_design -top filter_commit -part xc7z020clg400-2 -mode out_of_context
opt_design
write_verilog -force -mode funcsim post.v
exit
