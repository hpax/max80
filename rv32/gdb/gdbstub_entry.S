#include <asm.h>
#include <sections.h>
#include <thread.h>
#include <sys.h>
#include "gdbstub.h"

begin_func __debug, hot, global
	.cfi_signal_frame
	.cfi_undefined	ra
	/*
	 * Filter exceptions
	 */
	csrr	a0, dcsr
	pa.extru a2, a0, 9, 3		/* Byte inside bitmap */
.option push
.option norelax
	lbu	a1, %lo(gdbstub_xcpmask)(a2)
.option pop
	pa.extru a2, a0, 6, 3		/* Bit inside byte */
	bext	a2, a1, a2
	bnez	a2, .L_really_stop

	/*
	 * Redirect to the regular exception path
	 */
	pa.extru a0, a0, 6, 6		/* Full mcause value */
	csrw	mcause, a0
	csrr	a0, dpc
	csrw	mepc, a0
	/* Jump to the _irq entry point */
	la	a0, _irq
	csrw	dpc, a0

	/* Clear the context bits and the step flag */
	li	a0, (0x1f << 21) | 0x4
	csrc	dcsr, a0
	dret

.L_really_stop:
	/* Just in case, set up all registers from scratch */
	la	sp, ___dbg_stack + STACK_SIZE
	add	tp, sp, TCB_SIZE - STACK_SIZE
	pa.lai	gp, __global_pointer$

	/*
	 * Clear BREAK signal if needed
	 */
	.balign	4
	li	a1, TTY_STATUS_RX_BREAK
	sw	a1, TTY_STATUS(GDB_TTY)(zero)

	/*
	 * The gdbstub is too large for SRAM, so make sure DRAM is actually
	 * available...
	*/
	lbu	a0, dram_ready		/* A boolean flag */
	bne	a0, a2, 2f		/* a2 == 1 here */
1:
	call	gdbstub_run
	bnez	s2, 1b			/* Loop if gdbstub_run() != 0 */
2:
	dret
end_func ___debug
