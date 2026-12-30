include ../myriscv/tools/riscv-opts.mk

BUILD_DIR ?= /tmp/$(USER)/ai/max80-boot
BOOT_SRC ?= test/boot.c
CORE_FLAGS ?= $(FLAGS)
CORE_RUNTIME ?= 2 ms
STARTUP_SRC ?= test/startup.c
STARTUP_EXTRA_OBJS ?=
STARTUP_RAM_BASE := $(shell awk '$$2 == "SDRAM_ADDR" { print $$3 }' \
	../common/iodevs.h | xargs printf '%u')
LLVM := $(abspath ../myriscv/tools/llvm/bin)
TEST := $(abspath ../myriscv/test)
FLAGS := $(riscv_flags) -nostdlib -ffreestanding -fno-builtin \
	-DTHREAD_START_DIAGNOSTICS=0 \
	-I$(TEST)/include -I$(abspath ../myriscv/include) -I../common -I.
STARTUP_FLAGS := $(riscv_flags) -nostdlib -ffreestanding -fno-builtin -W -Wextra \
	-DTHREAD_START_DIAGNOSTICS=0 \
	-nostdlibinc -I. -I./include -I../common -I./fatfs/source \
	-I../tools/gnu/$(riscv_tuple)/include \
	-I$(abspath ../myriscv/include) -I$(TEST)/include
STARTUP_OBJS := $(addprefix $(BUILD_DIR)/,startup.o startup-init.o \
	startup-irq.o startup-thread.o startup-threadasm.o \
	startup-memset.o startup-memcpy.o startup-locks.o startup-notifier.o \
	startup-stacks.o)

.PHONY: check check-core check-startup check-indexed-load check-abc-reset check-abcdisk check-newlib-lock check-gdbstub check-sdcard-dma check-services
check:
	prove test/checksum.t test/romcopy-wait.t
	python3 test/romcopy-runtime.py
	python3 test/dram-bss.py
	python3 test/sysvars.py
	python3 test/ipaddr.py
	python3 test/common-deps.py
	$(MAKE) check-filesystem
	$(MAKE) check-rpc
	$(MAKE) check-thread-stack
	$(MAKE) check-esplink
	$(MAKE) -f test/boot.mk check-services BUILD_DIR=$(BUILD_DIR)/services
	python3 test/netserv.py
	$(MAKE) -f test/boot.mk check-abcdisk
	$(MAKE) -f test/boot.mk check-sdcard-dma
	$(MAKE) -f test/boot.mk check-core BUILD_DIR=$(BUILD_DIR)
	$(MAKE) -f test/boot.mk check-startup BUILD_DIR=$(BUILD_DIR)
	$(MAKE) -f test/boot.mk check-indexed-load BUILD_DIR=$(BUILD_DIR)
	$(MAKE) -f test/boot.mk check-abc-reset BUILD_DIR=$(BUILD_DIR)
	$(MAKE) -f test/boot.mk check-newlib-lock BUILD_DIR=$(BUILD_DIR)
	$(MAKE) -f test/boot.mk check-gdbstub BUILD_DIR=$(BUILD_DIR)

check-abcdisk:
	python3 test/abcdisk.py

check-sdcard-dma:
	python3 test/sdcard-dma.py

check-services:
	$(MAKE) -f test/boot.mk check-startup STARTUP_SRC=test/services-core.c \
		BUILD_DIR=$(BUILD_DIR)

check-core:
	mkdir -p $(BUILD_DIR)
	$(MAKE) -C $(TEST) lib/libtest.a
	$(LLVM)/clang $(CORE_FLAGS) -c $(BOOT_SRC) -o $(BUILD_DIR)/boot.o
	$(LLVM)/clang $(STARTUP_FLAGS) -c memset.S -o $(BUILD_DIR)/memset.o
	$(LLVM)/clang $(STARTUP_FLAGS) -c threadasm.S -o $(BUILD_DIR)/threadasm.o
	$(LLVM)/clang $(FLAGS) --ld-path=$(LLVM)/ld.lld \
		-Wl,-T,$(TEST)/test.ld -Wl,--gc-sections \
		-o $(BUILD_DIR)/boot.elf $(BUILD_DIR)/boot.o \
		$(BUILD_DIR)/memset.o $(BUILD_DIR)/threadasm.o $(CORE_EXTRA_OBJS) \
		$(TEST)/lib/libtest.a
	$(LLVM)/llvm-objcopy -O binary -R '.dram.*' \
		$(BUILD_DIR)/boot.elf $(BUILD_DIR)/boot.tcm.bin
	$(LLVM)/llvm-objcopy -O binary -j '.dram.*' \
		$(BUILD_DIR)/boot.elf $(BUILD_DIR)/boot.mem.bin
	hexdump -v -e '"" 8/4 "%08x " "\n"' $(BUILD_DIR)/boot.tcm.bin \
		> $(BUILD_DIR)/boot.tcm.hex
	hexdump -v -e '"" 8/4 "%08x " "\n"' $(BUILD_DIR)/boot.mem.bin \
		> $(BUILD_DIR)/boot.mem.hex
	$(MAKE) -C $(TEST)/bench run \
		TCM_INIT_FILE=$(BUILD_DIR)/boot.tcm.hex \
		MEM_INIT_FILE=$(BUILD_DIR)/boot.mem.hex \
		VSIMOPT='-c -onfinish exit $(CORE_VSIMOPT) -do "run $(CORE_RUNTIME); quit -f"' \
		> $(BUILD_DIR)/boot.log 2>&1
	grep ') PASS: test terminating' $(BUILD_DIR)/boot.log
	! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]|\) (FAIL|TRAP):' $(BUILD_DIR)/boot.log

check-indexed-load:
	$(MAKE) -f test/boot.mk check-core BOOT_SRC=test/indexed-load.S \
		BUILD_DIR=$(BUILD_DIR)/indexed-load

check-abc-reset:
	$(MAKE) -f test/boot.mk check-core BOOT_SRC=test/abc-reset.c \
		CORE_FLAGS='$(STARTUP_FLAGS)' BUILD_DIR=$(BUILD_DIR)/abc-reset

check-startup:
	mkdir -p $(BUILD_DIR)
	$(MAKE) max80.ild
	$(LLVM)/clang $(STARTUP_FLAGS) -c $(STARTUP_SRC) -o $(BUILD_DIR)/startup.o
	$(LLVM)/clang $(STARTUP_FLAGS) -DWAIT_FOR_CONNECT=0 \
		-c crt0.S -o $(BUILD_DIR)/startup-init.o
	$(LLVM)/clang $(STARTUP_FLAGS) -c irqasm.S -o $(BUILD_DIR)/startup-irq.o
	$(LLVM)/clang $(STARTUP_FLAGS) -c thread.c -o $(BUILD_DIR)/startup-thread.o
	$(LLVM)/clang $(STARTUP_FLAGS) -c stacks.S -o $(BUILD_DIR)/startup-stacks.o
	$(LLVM)/clang $(STARTUP_FLAGS) -c threadasm.S -o $(BUILD_DIR)/startup-threadasm.o
	$(LLVM)/clang $(STARTUP_FLAGS) -c memset.S -o $(BUILD_DIR)/startup-memset.o
	$(LLVM)/clang $(STARTUP_FLAGS) -c memcpy.S -o $(BUILD_DIR)/startup-memcpy.o
	$(LLVM)/clang $(STARTUP_FLAGS) -c locks.S -o $(BUILD_DIR)/startup-locks.o
	$(LLVM)/clang $(STARTUP_FLAGS) -c notifier.S -o $(BUILD_DIR)/startup-notifier.o
	$(LLVM)/clang $(STARTUP_FLAGS) --ld-path=$(LLVM)/ld.lld \
		-Wl,-T,max80.ild -Wl,--gc-sections \
		-Wl,--defsym,_reset=___reset -Wl,--defsym,STOP=-8 \
		-o $(BUILD_DIR)/startup.elf $(STARTUP_OBJS) $(STARTUP_EXTRA_OBJS) \
		-L../tools/gnu/$(riscv_tuple)/lib $(STARTUP_LIBS)
	$(LLVM)/llvm-objcopy -O binary -R '.dram.*' -R .tdata -R .tbss \
		$(BUILD_DIR)/startup.elf $(BUILD_DIR)/startup.tcm.bin
	$(LLVM)/llvm-objcopy -O binary -j '.dram.*' -j .tdata \
		$(BUILD_DIR)/startup.elf $(BUILD_DIR)/startup.mem.bin
	hexdump -v -e '"" 8/4 "%08x " "\n"' $(BUILD_DIR)/startup.tcm.bin \
		> $(BUILD_DIR)/startup.tcm.hex
	$(LLVM)/llvm-nm --radix=d $(BUILD_DIR)/startup.elf | \
		awk '$$3 == "__dram_init_start" { \
			printf "@%x\n", ($$1 % (2^25)) / 4 \
		}' > $(BUILD_DIR)/startup.mem.hex
	hexdump -v -e '"" 8/4 "%08x " "\n"' $(BUILD_DIR)/startup.mem.bin \
		>> $(BUILD_DIR)/startup.mem.hex
	$(MAKE) -C $(TEST)/bench run \
		TCM_INIT_FILE=$(BUILD_DIR)/startup.tcm.hex \
		MEM_INIT_FILE=$(BUILD_DIR)/startup.mem.hex \
		VSIMOPT='-c -onfinish exit -G/test/cpu/RESET_PC=48 \
			-G/test/cpu/MTVEC_ADDR_RESET=64 -G/test/cpu/IRQ_VECTOR_BITS=0 \
			-G/test/cpu/ram_base=$(STARTUP_RAM_BASE) \
			-do "run 200 us; quit -f"' > $(BUILD_DIR)/startup.log 2>&1
	grep ') PASS: test terminating' $(BUILD_DIR)/startup.log
	! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]|\) (FAIL|TRAP):' $(BUILD_DIR)/startup.log

check-newlib-lock:
	$(MAKE) newlib_lock.o locks.o
	$(MAKE) -f test/boot.mk check-startup STARTUP_SRC=test/newlib-lock.c \
		STARTUP_EXTRA_OBJS='newlib_lock.o' \
		STARTUP_LIBS=-lc BUILD_DIR=$(BUILD_DIR)/newlib-lock

check-gdbstub:
	$(MAKE) gdb/gdbstub.o gdb/regs.o gdb/regstbl.o ureg.o sync_code.o
	python3 test/gdbio.py
	python3 test/gdbxml.py
	$(MAKE) -f test/boot.mk check-core BOOT_SRC=test/gdbstub.c \
		CORE_FLAGS='$(STARTUP_FLAGS)' \
		CORE_EXTRA_OBJS='gdb/gdbstub.o gdb/regs.o gdb/regstbl.o ureg.o sync_code.o \
			../tools/gnu/$(riscv_tuple)/lib/libc.a' CORE_RUNTIME='5 ms' \
		CORE_VSIMOPT=-G/test/cpu/WITH_debug=1 BUILD_DIR=$(BUILD_DIR)/gdbstub
