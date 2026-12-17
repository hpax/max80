/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <asm.h>
#include <sections.h>
#include <thread.h>
#include <sys.h>
#include <riscv.h>
#include "gdbstub.h"

gdbstub_xcpmask = ___dbg_stack + (STACK_SIZE - 16)

begin_func_simple __debug, hot, global
	cfi_frame_top
	la	sp, gdbstub_xcpmask
	.cfi_def_cfa sp, 0

	li	a1, 'H'
	sb	a1, CON_DATA(zero)

	/*
	 * Filter exceptions
	 */
	csrr	s3, dcsr
	li	a1, MCAUSE_HALTREQ
	pa.extru a2, s3, 11, 1		/* Word inside bitmap */
	pa.extru s2, s3, 6, 6		/* Full mcause value */
	beq	s2, a1, .L_really_stop	/* Always stop on HALTREQ */

	lxsw	a1, (sp), a2
	csrr	a2, dpc
	bext	a1, a1, s2		/* bext uses only bottom 5 bits! */
	bnez	a1, .L_maybe_stop

.L_no_stop:
	/*
	 * Redirect to the regular exception path
	 */
	li	a1, 'X'
	sb	a1, CON_DATA(zero)

	csrw	mcause, s2
	csrw	mepc, a2
	/* Jump to the _irq entry point */
	la	a0, _irq
	csrw	dpc, a0

	/* Clear the context bits and the step flag */
	li	a0, (31 << 21) | 0x4
	csrc	dcsr, a0
	dret

	/* Reconnect if nonzero return AND still connected */
.L_restart:
	/* Restore the argument regsters */
	csrr	s3, dcsr
	pa.extru s2, s3, 6, 6

.L_maybe_stop:
	/* Only stop on exceptions if DTR is asserted on the debug TTY */
	lw	a1, TTY_STATUS(DEBUG_TTY)(zero)
	bext	a1, a1, CTZ(TTY_STATUS_DTR_IN)
	beqz	a1, .L_no_stop

.L_really_stop:
	pa.lai	gp, __global_pointer$
	add	tp, sp, TCB_SIZE - (STACK_SIZE - 8)

	li	a1, 'S'
	sb	a1, CON_DATA(zero)

1:
	li	a1, 'R'
	sb	a1, CON_DATA(zero)

	/*
	 * s2 = arg0 = cause code
	 * s3 = arg1 = dcsr
	 */
	call	gdbstub_run
	pa.bne.pn a0, zero, .L_restart

	li	a1, 'G'
	sb	a1, CON_DATA(zero)
	dret

end_func ___debug
