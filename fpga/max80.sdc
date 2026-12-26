# -*- tcl -*-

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

# Request/acknowledge toggles are held until acknowledged. Their first
# synchronizer stages are asynchronous samplers; bound propagation rather
# than requiring setup to the next edge of a different PLL output.
set fifo_pointer_controls [get_registers \
    {*|dcpkt_pointer:*|request *|dcpkt_pointer:*|acknowledge}]
set fifo_pointer_samplers [get_registers \
    {*|dcpkt_pointer:*|synchronizer:*|qreg0*}]
set_max_delay -from $fifo_pointer_controls -to $fifo_pointer_samplers 3.000ns

# A held snapshot is captured one cycle after the two-stage request
# synchronizer is observed: at least three destination periods after the
# earliest request sample. Give its payload two extra periods, retaining
# one period of margin.
set fifo_pointer_payload [get_registers {*|dcpkt_pointer:*|payload[*]}]
set fifo_pointer_capture [get_registers {*|dcpkt_pointer:*|q[*]}]
set_multicycle_path -from $fifo_pointer_payload -to $fifo_pointer_capture \
    -end -setup 3
set_multicycle_path -from $fifo_pointer_payload -to $fifo_pointer_capture \
    -end -hold 2

# USB flush flags only drive the asynchronous clears of these reset-release
# chains (their first D input is constant one). Ignore those reset paths,
# not the locally clocked D paths through the synchronizer chains.
set usb_fifo_flush [get_registers \
    {*|usb_cdc_channel:*|flush_tx_data *|usb_cdc_channel:*|flush_rx_data}]
set fifo_reset_stages [get_registers \
    {*|dcpktfifo:*|synchronizer:read_reset|qreg* *|dcpktfifo:*|synchronizer:write_reset|qreg*}]
set_false_path -from $usb_fifo_flush -to $fifo_reset_stages

# Memory selection anticipates valid DRAM return data by at least three
# SDRAM cycles. Allow two cycles through its data mux; keep OE and the
# DRAM return data itself single-cycle.
set abc_memory_select [get_registers {*|abcbus:*|abc_read_select[3]}]
set abc_data_out [get_registers {*|abcbus:*|abc_do[*]}]
set_multicycle_path -from $abc_memory_select -to $abc_data_out -setup 2
set_multicycle_path -from $abc_memory_select -to $abc_data_out -hold 1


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

# The CPU owns the descriptor and keeps it unchanged until both engines
# acknowledge START. Two-stage request synchronizers precede its capture;
# only the held payload, never the first control sampler, is multicycle.
set romcopy_descriptor [get_registers \
 {*|spirom:*|ramstart[*] *|spirom:*|romcmd[*] *|spirom:*|datalen[*] *|spirom:*|cmdlen[*] *|spirom:*|spi_dual *|spirom:*|spi_more *|spirom:*|write_ram}]
foreach destination [list $flash_clk $sdram_clk] {
    set_multicycle_path -from $romcopy_descriptor -to $destination -end -setup 2
    set_multicycle_path -from $romcopy_descriptor -to $destination -end -hold 1
}

# Each downloaded word stays in word_data until SDRAM commits its write.
# The two-stage request synchronizer gives two SDRAM periods to capture it.
set romcopy_word [get_registers {*|spirom:*|word_data[*]}]
set romcopy_ram_data [get_registers {*|spirom:*|ram_data[*]}]
set_multicycle_path -from $romcopy_word -to $romcopy_ram_data -end -setup 2
set_multicycle_path -from $romcopy_word -to $romcopy_ram_data -end -hold 1

# Snapshot the PIO result in sys_clk only after the synchronized completion.
set romcopy_input [get_registers {*|spirom:*|rom_input[*]}]
set romcopy_cpu_input [get_registers {*|spirom:*|cpu_input[*]}]
set_multicycle_path -from $romcopy_input -to $romcopy_cpu_input -end -setup 2
set_multicycle_path -from $romcopy_input -to $romcopy_cpu_input -end -hold 1

# -------- Random number generator pins are asynchronous --------
set_false_path -from [get_ports {rngio[*]}] -to [get_keepers *]
