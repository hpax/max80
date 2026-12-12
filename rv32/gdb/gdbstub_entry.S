#include <asm.h>
#include <sections.h>
#include <thread.h>
#include <sys.h>
#include <iodevs.h>

begin_func __debug, hot, global
	/* Just in case, set up all registers from scratch */
	la	sp, ___dbg_stack + STACK_SIZE
	add	tp, sp, TCB_SIZE - STACK_SIZE
	pa.lai	gp, __global_pointer$

	li	a1, 1

	/*
	 * Clear haltreq
	 */
	sw	a1, SYS_HALTACK, a0

	/*
	 * The gdbstub is too large for SRAM, so make sure DRAM is actually
	 * available...
	 */
	lbu	a0, dram_ready
	bne	a0, a1, 2f		/* DRAM not ready */
1:
	call	gdbstub_run
	bnez	s2, 1b			/* Loop if gdbstub_run() != 0 */
2:
	dret
end ___debug
