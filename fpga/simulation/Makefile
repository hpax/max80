# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>

VLIB ?= vlib
VLOG ?= vlog
VSIM ?= vsim
BUILD_DIR ?= /tmp/$(USER)/ai/max80-cpu-bus-questa
RTL := ../myriscv/rtl
SOURCES := $(RTL)/riscv.sv $(RTL)/types.sv $(RTL)/busif.sv ../sdram.sv \
	   ../cpu_bus.sv cpu_bus_test.sv

.PHONY: check-cpu-bus
check-cpu-bus:
	mkdir -p $(BUILD_DIR)
	$(VLIB) $(BUILD_DIR)/work
	$(VLOG) -sv -work $(BUILD_DIR)/work +incdir+..+$(RTL) $(SOURCES)
	cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work cpu_bus_test \
		-do $(CURDIR)/cpu_bus_test.tcl
