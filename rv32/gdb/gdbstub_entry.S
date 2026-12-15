#include <asm.h>
#include <sections.h>
#include <thread.h>
#include <sys.h>
#include "gdbstub.h"

gdbstub_xcpmask = ___dbg_stack + (STACK_SIZE - 16)

begin_func __debug, hot, global
	.cfi_signal_frame
	.cfi_undefined	ra
	la	sp, gdbstub_xcpmask

	li	a1, 'H'
	sb	a1, CON_DATA(zero)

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

	li	a1, 'X'
	sb	a1, CON_DATA(zero)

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
	li	a1, 'S'
	sb	a1, CON_DATA(zero)

	/* Just in case, set up all registers from scratch */
	add	tp, sp, TCB_SIZE - (STACK_SIZE - 8)
	pa.lai	gp, __global_pointer$

	/*
	 * Clear BREAK signal if needed
	 */
	li	a1, TTY_STATUS_RX_BREAK
	sw	a1, TTY_STATUS(GDB_TTY)(zero)

	/*
	 * If not intialized, do it now!
	 */
	lbu	a1, 8(sp)		/* init flag */
	beqz	a1, 2f

1:
	li	a1, 'R'
	sb	a1, CON_DATA(zero)

	call	gdbstub_run
	bnez	a0, 1b			/* Loop if gdbstub_run() != 0 */

	li	a1, 'G'
	sb	a1, CON_DATA(zero)
	dret

2:
	call	gdbstub_start
	j	1b
end_func ___debug
