/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <asm.h>
#include <sys.h>
#include <thread.h>

.macro	_stack name:req, size:req, section:req, align:req
	.pushsection \section, "aw", @nobits
	.balign	\align
	.globl	___stack_\name\()_tcb
	.type	___stack_\name\()_tcb, @object
___stack_\name\()_tcb:
	.space	TCB_SIZE
	.size	___stack_\name\()_tcb, TCB_SIZE

	.globl	___stack_\name\()_tp
	.type	___stack_\name\()_tp, @object
___stack_\name\()_tp:
	.space	\size - TCB_SIZE
	.size	___stack_\name\()_tp, \size - TCB_SIZE

	.globl	___stack_\name\()_top
___stack_\name\()_top:
	.popsection

	.long	___stack_\name\()_top
	.long	___stack_\name\()_tp
.endm

.macro	sram_stack name:req, size:req
	_stack \name, \size, ".stack", SRAM_STACK_ALIGN
.endm

.macro	dram_stack name:req, size:req
	_stack \name, \size, ".dram.stack", DRAM_STACK_ALIGN
.endm

/* --- THIS LIST MUST BE 1:1 WITH THREAD CONTEXT IDS --- */
begin_rodata ___thread_stacks, 8, hot, global
	sram_stack	machine, 1024		/* CTX_MACHINE */
	dram_stack	debug, 4096		/* CTX_DEBUG */
	dram_stack	2, 4096
	dram_stack	3, 4096
	sram_stack	main, 2048		/* MAIN_THREAD */
	sram_stack	esp, 1024		/* ESP_THREAD */
	dram_stack	filesystem, 8192	/* FILESYSTEM_THREAD */
	dram_stack	maintenance, 4096	/* MAINTENANCE_THREAD */
end ___thread_stacks
