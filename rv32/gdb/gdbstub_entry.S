#include <asm.h>
#include <sections.h>
#include <thread.h>
#include "gdbstub.h"

begin_func __debug, hot, global
	.cfi_signal_frame
	.cfi_undefined	ra
	/* Just in case, set up all registers from scratch */
	la	sp, ___dbg_stack + STACK_SIZE
	add	tp, sp, TCB_SIZE - STACK_SIZE
	pa.lai	gp, __global_pointer$

	/*
	 * Clear BREAK signal
	*/
	li	a1, TTY_STATUS_RX_BREAK
	sw	a1, TTY_STATUS(GDB_TTY)(zero)

	/* Test */
	li	a1, 'D'
	sb	a1, CON_DATA(zero)

	/*
	 * The gdbstub is too large for SRAM, so make sure DRAM is actually
	 * available...
	*/
	li	a1, 1
	lbu	a0, dram_ready
	bne	a0, a1, 2f		/* DRAM not ready */
1:
	call	gdbstub_run
	bnez	s2, 1b			/* Loop if gdbstub_run() != 0 */
2:
	dret
end_func ___debug
