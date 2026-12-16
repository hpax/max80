#include <thread.h>
#include <asm.h>
#include <sys.h>

/* __hot because it is used before SDRAM is ready */
begin_func_simple __init_thread, hot, global
	.cfi_undefined	ra	/* Top of frame */

	/* Get the invocation parameters */
	lw	a5, -8(sp)	/* Function to call */
	lw	s2, -4(sp)	/* preserve_none argument register */

	/* Enable interrupts for this context; a2 = context number */
	csrr	a2, pa.user_context
	bset	a3, zero, a2
	csrrs	zero, pa.cie, a3

	/* Invoke the thread routine */
	la	ra, __exit_thread
	jr	a5
end_func __init_thread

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
