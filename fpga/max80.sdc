# -*- tcl -*-
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>

# Clock constraints

# Input master clock for all PLLs
create_clock -name "clock_48" -period 20.834ns [get_ports {clock_48}]
create_clock -name "clock_16" -period 62.500ns [get_ports {clock_16}]
derive_pll_clocks

# RTC clock; asynchronous with all others
create_clock -name "rtc_32khz" -period 30517.578ns [get_ports {rtc_32khz}]
set_clock_groups -asynchronous -group {rtc_32khz}

# Automatically calculate clock uncertainty to jitter and other effects.
derive_clock_uncertainty

# Don't report signaltap clock problems...
set_false_path -to [get_registers sld_signaltap:*]

# -------- PLL clock mappings --------

set master_clk    [get_clocks {pll2|*|clk[0]}]
set sdram_clk     [get_clocks {*|pll3|*|clk[1]}]
set sdram_out_clk [get_clocks {*|pll3|*|clk[0]}]
set sys_clk       [get_clocks {*|pll3|*|clk[2]}]
set flash_clk     [get_clocks {*|pll3|*|clk[3]}]
set usb_clk       [get_clocks {*|pll3|*|clk[4]}]
set hdmi_clk      [get_clocks {*|pll4|*|clk[0]}]
set vid_clk       [get_clocks {*|pll4|*|clk[1]}]

set main_clocks   [get_clocks {pll*|*|clk[*] *|pll*|*|clk[*]}]

# Reset isn't actually a clock, but Quartus thinks it is
create_generated_clock -name rst_n \
    -source [get_nets {*|pll3|*|*clk[2]}] \
    [get_registers *|rst_n]
create_generated_clock -name hard_rst_n \
    -source [get_nets {*|pll3|*|*clk[2]}] \
    [get_registers *|hard_rst_n]

# Reset is asynchronous  with everything as far as we are concerned.
set_clock_groups -asynchronous \
    -group $main_clocks \
    -group [get_clocks {rst_n hard_rst_n}]

# Anything that feeds into a synchronizer is by definition
# asynchronous, but encode it as allowing multicycle of one
# clock, to limit the possible skew (but it is of course not possible
# to eliminate it...)
set synchro_inputs [get_registers *|synchronizer:*|qreg0*]
set synchro_inputs [remove_from_collection $synchro_inputs \
    [get_registers {*|dcpkt_pointer:*|synchronizer:*|qreg0*}]]
set_multicycle_path -from [all_clocks] -to $synchro_inputs \
    -start -setup 2
set_multicycle_path -from [all_clocks] -to $synchro_inputs \
    -start -hold 1

# Pointer requests use ordinary first-stage timing. A held snapshot is
# captured one cycle after the two-stage request synchronizer is observed:
# at least three destination periods after the earliest request sample.
# Give its payload two extra periods, retaining one period of margin.
set fifo_pointer_payload [get_registers {*|dcpkt_pointer:*|payload[*]}]
set fifo_pointer_capture [get_registers {*|dcpkt_pointer:*|q[*]}]
set_multicycle_path -from $fifo_pointer_payload -to $fifo_pointer_capture \
    -end -setup 3
set_multicycle_path -from $fifo_pointer_payload -to $fifo_pointer_capture \
    -end -hold 2


# -------- SDRAM I/O constraints --------

set sr_data_out [remove_from_collection [get_ports sr_*] sr_clk]
set sr_data_in  [get_ports {sr_dq[*]}]
set_max_skew -to $sr_data_out 0.100ns
set_input_delay  -clock $sdram_out_clk 0.500ns  $sr_data_in

#set_multicycle_path -from $sdram_clk -to $sdram_out_clk \
#    -start -setup 2
#set_multicycle_path -from $sdram_clk -to $sdram_out_clk \
#    -start -hold 0

# -------- SDRAM multicycle paths --------

# Data and the DRAM port's ready are registered together. The bridge
# registers ready at the next sys_clk edge; the CPU consumes data at the
# following edge. At 3:1 this gives at least four SDRAM periods.
set cpu_dram_rd [get_registers {*|max80_mem_bus:cpu_dram_port|dram_port:port|rd[*]}]
set_multicycle_path -from $cpu_dram_rd -to $sys_clk -start -setup 4
set_multicycle_path -from $cpu_dram_rd -to $sys_clk -start -hold 3

# The write address is latched one SDRAM edge before the stretched snoop
# becomes visible. A coincident sys_clk edge sees the old notification,
# so address consumption is at least two SDRAM periods after its launch.
set cpu_snoop_addr [get_registers {*|max80_mem_bus:cpu_dram_port|write_addr_q[*]}]
set_multicycle_path -from $cpu_snoop_addr -to $sys_clk -start -setup 2
set_multicycle_path -from $cpu_snoop_addr -to $sys_clk -start -hold 1

# Snoop request/prepare are sampled locally in the CPU domain before
# reaching the cache. The payload is held until completion and is first
# consumed one CPU edge after request_q, at least four SDRAM periods later.
set dma_probe_payload [get_registers \
 {*|dram_snoop_arbiter:*|dma_addr[*] *|dram_snoop_arbiter:*|dma_wdata[*] *|dram_snoop_arbiter:*|dma_wbe[*]}]
set_multicycle_path -from $dma_probe_payload -to $sys_clk -start -setup 4
set_multicycle_path -from $dma_probe_payload -to $sys_clk -start -hold 3

# The CPU captures hit/data with probe_done. SDRAM first samples done_q;
# response_data is captured only on the following edge, at least two
# SDRAM periods after the CPU response. Control samplers stay single-cycle.
set dma_probe_result [get_registers \
 {*|dram_snoop_arbiter:*|probe_hit *|dram_snoop_arbiter:*|probe_data[*]}]
set dma_probe_response [get_registers {*|dram_snoop_arbiter:*|response_data[*]}]
set_multicycle_path -from $dma_probe_result -to $dma_probe_response -end -setup 2
set_multicycle_path -from $dma_probe_result -to $dma_probe_response -end -hold 1

# -------- SD card register mailbox --------

# The SD mailbox holds requests through a two-stage control crossing;
# payloads are first consumed at least two SDRAM periods after launch.
# The reverse payload is held while a two-stage acknowledgement crosses
# back, and is consumed at least two CPU periods after launch.
set sd_request [get_registers \
 {*|sdcard:*|request_addr[*] *|sdcard:*|request_data[*] *|sdcard:*|request_wstrb[*]}]
set_multicycle_path -from $sd_request -to $sdram_clk -end -setup 2
set_multicycle_path -from $sd_request -to $sdram_clk -end -hold 1
set sd_response [get_registers {*|sdcard:*|response_data[*]}]
set sd_readback [get_registers {*|sdcard:*|rdata[*]}]
set_multicycle_path -from $sd_response -to $sd_readback -end -setup 2
set_multicycle_path -from $sd_response -to $sd_readback -end -hold 1

# -------- ABC-bus CPU register writes --------

# The XMMASK CPU write is edge-detected one SDRAM cycle after sampling
# valid. CPU address, byte enables, and data therefore have two SDRAM
# periods before capture; the first valid sampler remains single-cycle.
set abc_xmmask [get_registers {*|abcbus:*|abc800mac_xmmask[*]}]
set_multicycle_path -from $sys_clk -to $abc_xmmask -end -setup 2
set_multicycle_path -from $sys_clk -to $abc_xmmask -end -hold 1

# -------- SPI ROM multicycle paths --------

# CPU-writable registers
set romcopy_datalen [get_registers \
 {*|spirom:*|datalen[*] *|spirom:*|cmdlen[*] *|spirom:*|spi_dual *|spirom:*|spi_more *|spirom:*|is_*}]
set romcopy_romcmd [get_registers {*|spirom:*|romcmd[*]}]
set romcopy_ramstart [get_registers {*|spirom:*|ramstart[*]}]
set romcopy_go [get_registers {*|spirom:*|go_* *|spirom:*|irq}]
set romcopy_cpuregs [add_to_collection $romcopy_datalen $romcopy_romcmd]
set romcopy_cpuregs [add_to_collection $romcopy_cpuregs $romcopy_ramstart]
set romcopy_cpuregs [add_to_collection $romcopy_cpuregs $romcopy_go]

# CPU writes to the spirom registers are delayed by one ram_clk
set_multicycle_path -from $sys_clk -to $romcopy_cpuregs -end -setup 2
set_multicycle_path -from $sys_clk -to $romcopy_cpuregs -end -hold 1

# go_spi is delayed by the synchronizer, so other bits in the ROMCOPY_DATALEN
# register have some more time to settle.
set_multicycle_path -from $romcopy_datalen -to $flash_clk -end -setup 2
set_multicycle_path -from $romcopy_datalen -to $flash_clk -end -hold 1

# A load of romcmd does not affect the SPI unit for a minimum of 3 target
# clock cycles (in reality much more, since the CPU needs to
# write datalen in order to start the transfer).
set_multicycle_path -from $romcopy_romcmd -to $flash_clk -end -setup 3
set_multicycle_path -from $romcopy_romcmd -to $flash_clk -end -hold 2

# spi_active to spi_clk_en is a minimum of one clock cycle, which allows
# an extra clock cycle before spi_out_shr needs to stop resetting
set spi_active  [get_registers {*|spirom:*|spi_active}]
set spi_out_shr [get_registers {*|spirom:*|spi_out_shr[*]}]
set_multicycle_path -from $spi_active -to $spi_out_shr -end -setup 2
set_multicycle_path -from $spi_active -to $spi_out_shr -end -hold 1

# Reading ROMCOPY_INPUT while a transaction is pending is not supported.
# The CPU is supposed to wait for IRQ to get asserted; this is extremely
# conservative.
set romcopy_input [get_registers {*|spirom:*|spi_in_shr[*]}]
set_multicycle_path -from $romcopy_input -to $sys_clk -end -setup 2
set_multicycle_path -from $romcopy_input -to $sys_clk -end -hold 1

# -------- Random number generator pins are asynchronous --------
set_false_path -from [get_ports {rngio[*]}] -to [get_keepers *]
