/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <thread.h>
#include <ioregs.h>
#include <asm.h>
#include <sys.h>

/* __hot because it is used before SDRAM is ready */
begin_func_simple __init_thread, hot, global
	.cfi_undefined	ra	/* Top of frame */

	/* Get the invocation parameters */
	lw	s4, -8(sp)	/* Function to call */
	lw	s2, -4(sp)	/* preserve_none argument register */

#if THREAD_START_DIAGNOSTICS
	call init_thread_msg
#endif

	/* Enable interrupts for this context; s3 = context number */
	csrr	s3, pa.user_context
	bset	a3, zero, s3
	csrrs	zero, pa.cie, a3

	/* Invoke the thread routine */
	la	ra, __exit_thread
	jr	s4
end_func __init_thread

begin_srodata starting_thread_str
	.asciz "Starting thread: "
end starting_thread_str

begin_func_simple __exit_thread, global
	.cfi_undefined	ra
1:
	/*
	 * Note: there is no need to disable interrupts here as sp and tp
	 * are already valid, thus if the thread is restarted the it is
	 * safe if an interrupt is taken early.
	 */
	lw	sp, TCB_STACK(tp)	/* Reset the stack */
	csrr	a1, pa.user_context

	/* Remove self from runnable set */
	la	a2, ___runnable
	lr.w	a3, (a2)
	bclr	a3, a3, a1
	sc.w	zero, a3, (a2)

	/* Trap to the kernel for rescheduling */
	pa.trapeq CTRAP_SCHEDULE, zero, zero
	j	1b
end_func __exit_thread
