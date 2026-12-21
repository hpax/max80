/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <asm.h>
#include <sections.h>
#include <thread.h>
#include <sys.h>
#include <riscv.h>
#include "gdbstub.h"

begin_func_simple __debug, hot, global
	cfi_frame_top

	/*
	 * Filter exceptions
	 */
	csrr	s3, dcsr
	pa.extru a2, s3, 11, 1		/* Word inside bitmap */
	pa.extru s2, s3, 6, 6		/* Full mcause value */
	la	a0, ___gdbstub_opts
	lxsw	a1, (a0), a2
	bext	a2, s3, 12		/* dcsr.ebreaku */
	bext	a1, a1, s2		/* bext uses only bottom 5 bits! */
	bnez	a1, .L_maybe_stop

.L_no_stop:
	/*
	 * Redirect to the regular exception path
	 */
	csrw	mcause, s2
	csrw	mepc, s4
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
	csrr	s4, dpc
	pa.extru s2, s3, 6, 6

.L_maybe_stop:
	/* Only stop on exceptions if DTR is asserted on the debug TTY */
	lw	a1, TTY_STATUS(DEBUG_TTY)(zero)
	bext	a1, a1, CTZ(TTY_STATUS_DTR_IN)
	beqz	a1, .L_no_stop

.L_really_stop:
	pa.lai	gp, __global_pointer$
	la	a0, ___thread_stacks + CTX_DEBUG * THREAD_STACK_SIZE
	lw	sp, THREAD_STACK_TOP(a0)
	.cfi_def_cfa sp, 0
	lw	tp, THREAD_STACK_TCB(a0)
	add	tp, tp, TCB_SIZE

	/*
	 * s2 = arg0 = cause code
	 * s3 = arg1 = dcsr
	 * s4 = arg2 = dpc
	 */
	call	gdbstub_run
#if 0
	pa.bne.pn a0, zero, .L_restart
#endif
	dret

end_func ___debug
