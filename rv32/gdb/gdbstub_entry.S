#include <asm.h>
#include <sections.h>
#include <thread.h>
#include <sys.h>
#include "gdbstub.h"

gdbstub_xcpmask = ___dbg_stack + (STACK_SIZE - 8)

begin_func __debug, hot, global
	.cfi_signal_frame
	.cfi_undefined	ra
	la	sp, gdbstub_xcpmask

	/*
	 * Filter exceptions
	 */
	csrr	a0, dcsr
	pa.extru a2, a0, 11, 1		/* Word inside bitmap */
	pa.extru a0, a0, 6, 6		/* Full mcause value */
	lxsw	a1, (sp), a2
	csrr	a2, dpc
	bext	a1, a1, a0		/* bext uses only bottom 5 bits! */
	bnez	a1, .L_really_stop

	/*
	 * Redirect to the regular exception path
	 */
	csrw	mcause, a0
	csrw	mepc, a2
	/* Jump to the _irq entry point */
	la	a0, _irq
	csrw	dpc, a0

	/* Clear the context bits and the step flag */
	li	a0, (0x1f << 21) | 0x4
	csrc	dcsr, a0
	dret

.L_really_stop:
	/* Just in case, set up all registers from scratch */
	add	tp, sp, TCB_SIZE - (STACK_SIZE - 8)
	pa.lai	gp, __global_pointer$

	/*
	 * Clear BREAK signal if needed
	 */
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
