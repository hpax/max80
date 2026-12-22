/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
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

#define STACK_SIZE	640	/* Default stack size per context */
#define MAIN_STACK_SIZE	2048	/* ABC service and console call chains */
#define FILESYSTEM_STACK_SIZE 8192
#define MAINTENANCE_STACK_SIZE 4096
#define THREADS		6
#define CTX_MACHINE	0	/* Machine context ID */
#define CTX_DEBUG	1	/* Debug context ID */
#define MIN_THREAD	2	/* Context for the highest priority thread */
#define MAIN_THREAD	4	/* Task ID/priority of main() */
#define ABC_THREAD	MAIN_THREAD
#define ESP_THREAD	5	/* Below ABC user-mode I/O service */
#define FILESYSTEM_THREAD 6
#define MAINTENANCE_THREAD 7
#define MAX_THREAD	7

#define ICACHE_SIZE	(0x1 << ICACHE_BITS)
#define DCACHE_SIZE	(0x1 << DCACHE_BITS)
#define CBO_BITS	2	/* log2(cbo block size) */
#define CBO_BLK		(0x1 << CBO_BITS)

#define SDRAM_SIZE      (0x1 << SDRAM_BITS)
#define SDRAM_MASK      (SDRAM_SIZE - 1)
#define SDRAM_END       (SDRAM_ADDR + SDRAM_SIZE)
#define DCACHE_CAR_ADDR	((SDRAM_ADDR & ~(SDRAM_SIZE - 1)) | (0x1 << DCACHE_CAR_BIT))
#define DCACHE_CAR_END	(DCACHE_CAR_ADDR + DCACHE_SIZE)

/* Starting offset in flash for non-FPGA use */
#define ROM_OFFSET	0x100000

#endif /* SYS_H */
