#ifndef SYS_H
#define SYS_H

/*
 * Various constants that need to match the hardware configuration.
 * This file must be includable from assembly and from a linker script.
 *
 * The base constants should be defined in iodevs.conf; this file contains
 * derived constants.
 */

#include "compiler.h"
#include "iodevs.h"

#define SRAM_SIZE      (0x1 << SRAM_BITS)
#define SRAM_MASK      (SRAM_SIZE - 1)
#define SRAM_END       (SRAM_ADDR + SRAM_SIZE)

#define STACK_BITS	9
#define STACK_SIZE	(0x1 << STACK_BITS)
#define IRQSTACK_BITS	9
#define IRQSTACK_SIZE	(0x1 << IRQSTACK_BITS)
#define THREADS		7
#define MAIN_THREAD	4		/* Task ID/priority of main() */

#define ICACHE_SIZE	(0x1 << ICACHE_BITS)
#define DCACHE_SIZE	(0x1 << DCACHE_BITS)

#define SDRAM_SIZE      (0x1 << SDRAM_BITS)
#define SDRAM_MASK      (SDRAM_SIZE - 1)
#define SDRAM_END       (SDRAM_ADDR + SDRAM_SIZE)

/* Starting offset in flash for non-FPGA use */
#define ROM_OFFSET	0x100000

#endif /* SYS_H */
