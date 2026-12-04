#include <thread.h>
#include <asm.h>
#include <sys.h>

/* __hot because it is used before SDRAM is ready */
begin_func __init_thread, hot, global
	/* Get the arguments */
	lw	ra, -8(sp)
	lw	a0, -4(sp)

	/* Enable interrupts for this context */
	csrrs	zero, pa.cie, a2

	/* Invoke the thread routine */
	jalr	ra
	tail	__exit_thread
end __init_thread

begin_func __exit_thread, global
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

	/* Trap to the kernel for rescheduling*/
	pa.trapeq CTRAP_SCHEDULE, zero, zero
	j	1b
end __exit_thread
