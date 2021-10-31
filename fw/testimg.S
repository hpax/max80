#include "sys.h"

	.section ".dram.test","a"

	.balign 16
	.globl __dram_test_start
__dram_test_start:
	/* Override the rom offset pointer */
	.long 0, 0, 0
	.long __dram_test_start - SDRAM_ADDR + ROM_OFFSET + SRAM_SIZE

	.incbin "testimg.bin", 16
	.type __dram_test_start, @object
	.size __dram_test_start, . - __dram_test_start

	.globl __dram_test_end
__dram_test_end:

	.globl __dram_test_size
	__dram_test_size = . - __dram_test_start
