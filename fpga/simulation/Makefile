
VLIB ?= vlib
VLOG ?= vlog
VSIM ?= vsim
BUILD_DIR ?= /tmp/$(USER)/ai/max80-cpu-bus-questa
RTL := ../../myriscv/rtl
SOURCES := ../../common/ioconst.sv $(RTL)/riscv.sv $(RTL)/types.sv \
	   $(RTL)/busif.sv ../sdram.sv ../dram_snoop.sv \
	   ../cpu_bus.sv cpu_bus_test.sv
CORE_SOURCES := $(addprefix $(RTL)/,functions.sv counter.sv tcm.sv shifter.sv \
		rv32c.sv regfile.sv pipeline.sv myriscv.sv mult.sv ldst.sv \
		fetch.sv backend.sv decode.sv alu.sv rng.sv icache.sv dcache.sv)
CORE_IP := $(addprefix ../../myriscv/quartus/,altmult18.v altmult14.v altmult18x15x2.v)
SPIROM_FLASH_DELAYS ?= 200 4500 6000

.PHONY: check check-cpu-bus check-cpu-console check-cpu-csr check-spirom check-abcbus check-dma-snoop check-usb-endpoint-mux check-serial check-dcpktfifo check-sdcard check-esp
check: check-cpu-bus check-cpu-console check-cpu-csr check-spirom check-abcbus check-dma-snoop check-usb-endpoint-mux check-serial check-dcpktfifo check-sdcard check-esp

check-esp: check-cpu-bus
	$(VLOG) -sv -work $(BUILD_DIR)/work +incdir+..+$(RTL) \
		$(RTL)/functions.sv $(RTL)/dcache.sv ../esp.sv esp_test.sv
	set -e; for phase in 0 2000 4000; do \
	for gap in 50000 100000 173000; do \
		log=esp_test_$${phase}_$$gap.log; \
		(cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
			-l $$log esp_test -gcpu_phase=$$phase -gsd_gap_ps=$$gap \
			-do $(CURDIR)/cpu_bus_test.tcl); \
		test -f $(BUILD_DIR)/$$log; \
		! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' \
			$(BUILD_DIR)/$$log || exit 1; \
		grep -q 'ESP PASS' $(BUILD_DIR)/$$log; \
	done; done
	cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
		-l esp_boundary.log esp_test -gspi_half_ps=12500 -gboundary_only=1 \
		-do $(CURDIR)/cpu_bus_test.tcl
	! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' $(BUILD_DIR)/esp_boundary.log
	grep -q 'ESP PASS' $(BUILD_DIR)/esp_boundary.log

check-cpu-console: check-cpu-bus
	$(MAKE) -C $(RTL) params.vh
	$(VLOG) -sv -work $(BUILD_DIR)/work +incdir+..+$(RTL) \
		$(CORE_IP) $(CORE_SOURCES) ../sdcard.sv cpu_console_test.sv
	rm -f $(BUILD_DIR)/cpu_console_test.log
	cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
		-L altera_mf_ver -L lpm_ver -l cpu_console_test.log cpu_console_test \
		+tcm_init=$(CURDIR)/cpu_console_test.hex -do $(CURDIR)/cpu_bus_test.tcl
	test -f $(BUILD_DIR)/cpu_console_test.log
	! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' $(BUILD_DIR)/cpu_console_test.log
	grep -q 'CPU CONSOLE PASS' $(BUILD_DIR)/cpu_console_test.log

check-cpu-csr: check-cpu-bus
	$(MAKE) -C $(RTL) params.vh
	$(VLOG) -sv -work $(BUILD_DIR)/work +incdir+..+$(RTL) \
		$(CORE_IP) $(CORE_SOURCES) cpu_csr_test.sv
	set -e; for delay in 0 4 12; do \
		log=cpu_csr_$$delay.log; \
		rm -f $(BUILD_DIR)/$$log; \
		(cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
			-L altera_mf_ver -L lpm_ver -l $$log cpu_csr_test \
			-gmemory_delay=$$delay +tcm_init=$(CURDIR)/cpu_csr_test.hex \
			-do $(CURDIR)/cpu_bus_test.tcl); \
		! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' \
			$(BUILD_DIR)/$$log; \
		grep -q 'CPU CSR PASS' $(BUILD_DIR)/$$log; \
	done

check-sdcard:
	mkdir -p $(BUILD_DIR)
	test -d $(BUILD_DIR)/work || $(VLIB) $(BUILD_DIR)/work
	$(VLOG) -sv -work $(BUILD_DIR)/work +incdir+..+$(RTL) \
		$(RTL)/riscv.sv $(RTL)/types.sv $(RTL)/busif.sv \
		../sdram.sv ../dram_snoop.sv ../sdcard.sv sdcard_test.sv
	set -e; for phase in 0 2 4; do \
		rm -f $(BUILD_DIR)/sdcard_test_$$phase.log; \
		(cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
			-l sdcard_test_$$phase.log sdcard_test \
			-gphase=$$phase -do $(CURDIR)/cpu_bus_test.tcl); \
		test -f $(BUILD_DIR)/sdcard_test_$$phase.log; \
		! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' \
			$(BUILD_DIR)/sdcard_test_$$phase.log || exit 1; \
		grep -q 'SDCARD PASS phase=' $(BUILD_DIR)/sdcard_test_$$phase.log; \
	done

check-dcpktfifo:
	mkdir -p $(BUILD_DIR)
	test -d $(BUILD_DIR)/work || $(VLIB) $(BUILD_DIR)/work
	$(VLOG) -sv -work $(BUILD_DIR)/work ../synchro.sv ../dcpktfifo.sv dcpktfifo_test.sv
	set -e; for phase in 0 1 2 3 4 5; do \
		(cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
			-l dcpktfifo_test_$$phase.log dcpktfifo_test \
			-gphase=$$phase -do $(CURDIR)/cpu_bus_test.tcl); \
		test -f $(BUILD_DIR)/dcpktfifo_test_$$phase.log; \
		! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' \
			$(BUILD_DIR)/dcpktfifo_test_$$phase.log || exit 1; \
	done
	cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
		-l dcpktfifo_async.log dcpktfifo_test -gread_period=11 -gphase=1 \
		-do $(CURDIR)/cpu_bus_test.tcl
	test -f $(BUILD_DIR)/dcpktfifo_async.log
	! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' $(BUILD_DIR)/dcpktfifo_async.log

check-serial:
	mkdir -p $(BUILD_DIR)
	test -d $(BUILD_DIR)/work || $(VLIB) $(BUILD_DIR)/work
	$(VLOG) -sv -work $(BUILD_DIR)/work +incdir+.. \
		../ip/fifo.v ../serial.sv serial_test.sv
	cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
		-L altera_mf_ver -l serial_test.log serial_test -do $(CURDIR)/cpu_bus_test.tcl
	test -f $(BUILD_DIR)/serial_test.log
	! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' $(BUILD_DIR)/serial_test.log

check-usb-endpoint-mux:
	mkdir -p $(BUILD_DIR)
	test -d $(BUILD_DIR)/work || $(VLIB) $(BUILD_DIR)/work
	$(VLOG) -sv -work $(BUILD_DIR)/work +incdir+../usb/usb_serial/src_v \
		../usb/usb_serial/src_v/usbf_device_core.sv usb_endpoint_mux_test.sv
	cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
		-l usb_endpoint_mux_test.log usb_endpoint_mux_test -do $(CURDIR)/cpu_bus_test.tcl
	test -f $(BUILD_DIR)/usb_endpoint_mux_test.log
	! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' $(BUILD_DIR)/usb_endpoint_mux_test.log

check-cpu-bus:
	mkdir -p $(BUILD_DIR)
	test -d $(BUILD_DIR)/work || $(VLIB) $(BUILD_DIR)/work
	$(VLOG) -sv -work $(BUILD_DIR)/work +incdir+..+$(RTL) $(SOURCES)
	cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work -l cpu_bus_test.log cpu_bus_test \
		-do $(CURDIR)/cpu_bus_test.tcl
	test -f $(BUILD_DIR)/cpu_bus_test.log
	! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' $(BUILD_DIR)/cpu_bus_test.log

check-spirom: check-cpu-bus
	$(VLOG) -sv -work $(BUILD_DIR)/work +incdir+.. \
		../ip/ddio_out.v ../synchro.sv ../spirom.sv spirom_test.sv
	set -e; for delay in $(SPIROM_FLASH_DELAYS); do \
	for settings in 0:3731:1137 2:4813:271 4:6179:2103; do \
		phase=$${settings%%:*}; rest=$${settings#*:}; \
		half=$${rest%%:*}; offset=$${rest#*:}; \
		log=spirom_test_$${phase}_$${half}_$$delay.log; \
		rm -f $(BUILD_DIR)/$$log; \
		(cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
			-L altera_mf_ver -l $$log spirom_test \
			-gcpu_phase=$$phase -grom_half_ps=$$half -grom_phase_ps=$$offset \
			-gflash_delay_ps=$$delay \
			-do $(CURDIR)/cpu_bus_test.tcl); \
		test -f $(BUILD_DIR)/$$log; \
		! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' \
			$(BUILD_DIR)/$$log || exit 1; \
		grep -q "SPIROM PASS cpu_phase=$$phase rom_half_ps=$$half:" \
			$(BUILD_DIR)/$$log; \
	done; done

check-dma-snoop: check-cpu-bus
	$(VLOG) -sv -work $(BUILD_DIR)/work +incdir+..+$(RTL) \
		$(RTL)/functions.sv $(RTL)/dcache.sv dram_snoop_test.sv dram_cache_test.sv
	set -e; for phase in 0 10 20; do \
		(cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
			-l dram_snoop_test_$$phase.log dram_snoop_test \
			-gcpu_phase=$$phase -do $(CURDIR)/cpu_bus_test.tcl); \
		test -f $(BUILD_DIR)/dram_snoop_test_$$phase.log; \
		! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' \
			$(BUILD_DIR)/dram_snoop_test_$$phase.log; \
		(cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
			-l dram_bypass_test_$$phase.log dram_snoop_test \
			-gcpu_phase=$$phase -gbypass_abc=1 \
			-do $(CURDIR)/cpu_bus_test.tcl); \
		! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' \
			$(BUILD_DIR)/dram_bypass_test_$$phase.log; \
	done
	cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
		-l dram_cache_test.log dram_cache_test -do $(CURDIR)/cpu_bus_test.tcl
	test -f $(BUILD_DIR)/dram_cache_test.log
	! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' $(BUILD_DIR)/dram_cache_test.log

check-abcbus: check-spirom
	$(VLOG) -sv -work $(BUILD_DIR)/work +incdir+.. ../ip/abcmapram.v \
		../sam.sv ../abcbus.sv abcbus_test.sv
	cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
		-L altera_mf_ver -l abcbus_6mhz.log abcbus_test -do $(CURDIR)/cpu_bus_test.tcl
	test -f $(BUILD_DIR)/abcbus_6mhz.log
	! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' $(BUILD_DIR)/abcbus_6mhz.log
	cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
		-L altera_mf_ver -l abcbus_3mhz.log abcbus_test -gabc_mhz=3 -do $(CURDIR)/cpu_bus_test.tcl
	test -f $(BUILD_DIR)/abcbus_3mhz.log
	! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' $(BUILD_DIR)/abcbus_3mhz.log
	set -e; for mhz in 3 6; do \
	  (cd $(BUILD_DIR) && $(VSIM) -c -onfinish exit -lib work \
	    -L altera_mf_ver -l abcbus_dma_$${mhz}mhz.log abcbus_test \
	    -gabc_mhz=$$mhz -gbackground_dma=1 \
	    -do $(CURDIR)/cpu_bus_test.tcl); \
	  ! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]' \
	    $(BUILD_DIR)/abcbus_dma_$${mhz}mhz.log; \
	done
