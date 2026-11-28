# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>

VLIB ?= vlib
VLOG ?= vlog
VSIM ?= vsim
BUILD_DIR ?= /tmp/$(USER)/ai/max80-cpu-bus-questa
RTL := ../myriscv/rtl
SOURCES := $(RTL)/riscv.sv $(RTL)/types.sv $(RTL)/busif.sv ../sdram.sv \
	   ../cpu_bus.sv cpu_bus_test.sv

.PHONY: check check-cpu-bus check-spirom
check: check-cpu-bus check-spirom
check-cpu-bus:
	mkdir -p $(BUILD_DIR)
	test -d $(BUILD_DIR)/work || $(VLIB) $(BUILD_DIR)/work
	$(VLOG) -sv -work $(BUILD_DIR)/work +incdir+..+$(RTL) $(SOURCES)
	cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work cpu_bus_test \
		-do $(CURDIR)/cpu_bus_test.tcl

check-spirom: check-cpu-bus
	$(VLOG) -sv -work $(BUILD_DIR)/work +incdir+.. ../ip/ddufifo.v \
		../ip/ddio_out.v ../synchro.sv ../spirom.sv spirom_test.sv
	cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
		-L altera_mf_ver spirom_test -do $(CURDIR)/cpu_bus_test.tcl
