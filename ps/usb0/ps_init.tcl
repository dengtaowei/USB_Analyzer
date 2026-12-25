# PS configuration for the Navigator V3.9 RAM test, leaving the PL probe intact.
set dma [expr {$argc == 1 && [lindex $argv 0] eq "dma"}]
set root [file normalize [file dirname [info script]]/../../build/[expr {$dma ? "dma" : "usb0"}]]
file mkdir $root
cd $root
create_project nav_usb0 ps -part xc7z020clg400-2 -force
create_bd_design system
set ps [create_bd_cell -type ip -vlnv xilinx.com:ip:processing_system7:5.5 ps7]
set_property -dict {
 CONFIG.PCW_CRYSTAL_PERIPHERAL_FREQMHZ 33.333333
 CONFIG.PCW_PRESET_BANK0_VOLTAGE {LVCMOS 3.3V}
 CONFIG.PCW_PRESET_BANK1_VOLTAGE {LVCMOS 1.8V}
 CONFIG.PCW_USE_M_AXI_GP0 1 CONFIG.PCW_EN_CLK0_PORT 0 CONFIG.PCW_EN_RST0_PORT 1
 CONFIG.PCW_USE_FABRIC_INTERRUPT 1 CONFIG.PCW_IRQ_F2P_INTR 1
 CONFIG.PCW_UART0_PERIPHERAL_ENABLE 1 CONFIG.PCW_UART0_UART0_IO {MIO 14 .. 15}
 CONFIG.PCW_SD0_PERIPHERAL_ENABLE 1 CONFIG.PCW_SD0_SD0_IO {MIO 40 .. 45}
 CONFIG.PCW_SD0_GRP_CD_ENABLE 1 CONFIG.PCW_SD0_GRP_CD_IO {MIO 10}
 CONFIG.PCW_SDIO_PERIPHERAL_FREQMHZ 100
 CONFIG.PCW_I2C0_PERIPHERAL_ENABLE 1 CONFIG.PCW_I2C0_I2C0_IO EMIO
 CONFIG.PCW_USB0_PERIPHERAL_ENABLE 1 CONFIG.PCW_USB0_USB0_IO {MIO 28 .. 39}
 CONFIG.PCW_GPIO_MIO_GPIO_ENABLE 1 CONFIG.PCW_GPIO_MIO_GPIO_IO {MIO}
 CONFIG.PCW_UIPARAM_DDR_MEMORY_TYPE {DDR 3 (Low Voltage)}
 CONFIG.PCW_UIPARAM_DDR_BUS_WIDTH {32 Bit}
 CONFIG.PCW_UIPARAM_DDR_PARTNO {MT41K256M16 RE-125}
} $ps
# Linux usb-nop-xceiv asserts the active-low reset on MIO9.
make_bd_intf_pins_external [get_bd_intf_pins ps7/DDR]
make_bd_intf_pins_external [get_bd_intf_pins ps7/FIXED_IO]
set clk [create_bd_port -dir I -type clk -freq_hz 60000000 sys_clk]
if {$dma} {
 set_property -dict {CONFIG.PCW_USE_S_AXI_HP0 1 CONFIG.PCW_S_AXI_HP0_DATA_WIDTH 64} $ps
 connect_bd_net $clk [get_bd_pins ps7/S_AXI_HP0_ACLK]
}
connect_bd_net $clk [get_bd_pins ps7/M_AXI_GP0_ACLK]
save_bd_design
generate_target all [get_files system.bd]
file copy -force ps/nav_usb0.gen/sources_1/bd/system/ip/system_ps7_0/ps7_init.tcl ps7_init.tcl
puts "PS USB0 init ready"
exit
