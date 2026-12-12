# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
include ../myriscv/tools/riscv-opts.mk

BUILD_DIR ?= /tmp/$(USER)/ai/max80-boot
LLVM := $(abspath ../myriscv/tools/llvm/bin)
TEST := $(abspath ../myriscv/test)
FLAGS := $(riscv_flags) -nostdlib -ffreestanding -fno-builtin \
	-I$(TEST)/include -I$(abspath ../myriscv/include) -I../common -I.

.PHONY: check
check:
	prove test/checksum.t test/romcopy-wait.t
	mkdir -p $(BUILD_DIR)
	$(MAKE) -C $(TEST) lib/libtest.a
	$(LLVM)/clang $(FLAGS) -c test/boot.c -o $(BUILD_DIR)/boot.o
	$(LLVM)/clang $(FLAGS) -c memset.S -o $(BUILD_DIR)/memset.o
	$(LLVM)/clang $(FLAGS) -c threadasm.S -o $(BUILD_DIR)/threadasm.o
	$(LLVM)/clang $(FLAGS) --ld-path=$(LLVM)/ld.lld \
		-Wl,-T,$(TEST)/test.ld -Wl,--gc-sections \
		-o $(BUILD_DIR)/boot.elf $(BUILD_DIR)/boot.o \
		$(BUILD_DIR)/memset.o $(BUILD_DIR)/threadasm.o $(TEST)/lib/libtest.a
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
		VSIMOPT='-c -onfinish exit -do "run 2 ms; quit -f"' \
		> $(BUILD_DIR)/boot.log 2>&1
	grep ') PASS: test terminating' $(BUILD_DIR)/boot.log
	! grep -Eq '\*\* (Error|Fatal)|Errors: [1-9]|\) (FAIL|TRAP):' $(BUILD_DIR)/boot.log
