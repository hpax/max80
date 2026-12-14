#include <asm.h>
#include <irq.h>
#include <thread.h>
#include <sys.h>
#include <ctrap.h>

/*
 * The part of the mutex/semaphore code that is executed in user mode
 */
begin_func sem_down, hot, global
	lr.h	a1, (a0)
	bgez	a1, 1f			/* Contended? */
	add	a1, a1, 1		/* No, just claim a free slot */
	sc.h	a0, a1, (a0)		/* a0 <- 0 */
	ret
1:
	pa.trapeq CTRAP_BLOCK_SEM, zero, zero
	/* Returns via __thread_yield_resume */
end_func sem_down

begin_func sem_up, hot, global
	lr.w	a1, (a0)		/* Waiter/count */
	bgtz	a1, 1f			/* At least one waiter */
	add	a1, a1, -1		/* Decrement count (= free slot) */
	sc.h	a0, a1, (a0)		/* Save count and unlock, a0 <- 0 */
	ret

1:
	/* At least one task to wake up */
	lw	a3, __runnable
	ctz	a2, a1			/* Lowest waiter in the mask */
	bclr	a1, a1, a2		/* Remove it from the mask */
	bset	a3, a3, a2		/* Add it to the runnable set */
	sw	a3, __runnable, a4
	csrr	a4, pa.sys_context	/* Never wait in system mode! */
	sc.w	a0, a1, (a0)		/* Update waiter mask and unlock */
	pa.trapltu CTRAP_YIELD, a2, a4
	ret
end_func sem_up

begin_func rmutex_get, hot, global
	csrr	a2, pa.user_context
	lr.w	a1, (a0)
	bnez	a1, 1f			/* Zero if completely idle */
	sc.w	a0, a2, (a0)		/* Claim the mutex (a0 <- 0) */
	ret

	.balign 4
1:	/* Not idle */
	and	a3, a1, 31		/* Owner mask */
	bne	a2, a3, 2f		/* Is it mine? */
	add	a1, a1, 32		/* Mine, increase count */
	sc.w	a0, a1, (a0)
	ret

	.balign 4
2:	/* Not mine, needs to sleep */
	add	a0, a0, 4		/* Waiter mask */
	pa.trapeq CTRAP_BLOCK_MUTEX, zero, zero
	/* Returns via __thread_yield_resume */
end_func rmutex_get

begin_func rmutex_put, hot, global
	/*
	 * Read the owner/count element. This doesn't need to be locked:
	 * either this thread already owns the mutex, or we will take
	 * no action.
	 */
	lw	a1, (a0)
	csrr	a2, pa.user_context
	/* Verify that this mutex was held by this thread! */
	and	a3, a1, 31		/* Owner mask */
	pa.trapne CTRAP_BAD_RMUTEX_PUT, a2, a3
	add	a1, a1, -32		/* Reduce count */
	bltz	a1, 2f			/* Was this the last one? */
	sw	a1, (a0)		/* No, just update the count */
	li	a0, 0
	ret

2:
	add	a4, a0, 4		/* Waiter mask pointer */
	lr.w	a1, (a4)		/* Get waiter mask and lock */
	csrr	a2, pa.sys_context	/* Don't suspend in machine mode! */
	bnez	a1, 3f			/* Processes waiting? */
	/* No waiters */
	sc.w	a0, a1, (a0)		/* Clear owner, unlock, a0 <- 0 */
	ret

3:
	ctz	a3, a1			/* Lowest waiter */
	sw	a3, (a0)		/* Make it the owner (count = 0) */
	lw	a5, __runnable
	bclr	a1, a1, a3		/* Remove from waiters */
	bset	a5, a5, a3		/* Make runnable */
	sw	a5, __runnable, a0
	sc.w	a0, a1, (a4)		/* Update waiter mask, unlock */
	pa.trapltu CTRAP_YIELD, a3, a2	/* Schedule if needed */
	ret
end_func rmutex_put

/*
 * Common code for recsuming from block or yield trap
 */
begin_func __thread_yield_resume, hot, global
	sb	zero, TCB_BLKTYPE(tp)	/* Mark as not blocked */
	csrr	a0, cycle
	sub	a0, a0, a1		/* a1 = saved sleep start time */
	ret
end_func __thread_yield_resume

/* ------------------------------------------------------------------
 * Machine mode code
 * ------------------------------------------------------------------ */

/*
 * mutex_get() triggered blocking
 */
begin_func ___trap_thread_block, hot, global
	/*
	 * On entry:
	 * user a0 = waiter mask
	 * sys  a0 = block type (MCAUSE)
	 * sys  a1 = user context
	 * sys  tp = user tp
	 *
	 * Expected on exit (via ___thread_block_yield_resume)
	 * user a1 = time sleep entered
	 */
	pa.add.xu a2, a0, zero		/* Waiter mask */
	sb	a0, TCB_BLKTYPE(tp)	/* Blocking reason/object type */
	lw	a3, __runnable
	lw	a4, (a2)
	bclr	a3, a3, a1		/* Remove self from runnable set */
	sw	a3, __runnable, t1
	bset	a4, a4, a1		/* Add self to waiter set */
	sw	a4, (a2)
	tail	__trap_thread_yield
end_func ___trap_thread_block

/* Yield to higher priority thread */
begin_func ___trap_thread_yield, hot, global
	csrr	a2, cycle
	pa.add.ux a1, a2, zero		/* Suspend start time in user a1 */
	la	a2, __thread_yield_resume	/* Restart address */
	csrw	mepc, a2
	ret
end_func ___trap_thread_yield

	.globl	irqhandler_ctrap_1	/* CTRAP_YIELD */
irqhandler_ctrap_1 = ___trap_thread_yield
	.globl	irqhandler_ctrap_2	/* CTRAP_BLOCK_SEM */
irqhandler_ctrap_2 = ___trap_thread_block
	.globl	irqhandler_ctrap_3	/* CTRAP_BLOCK_RMUTEX */
irqhandler_ctrap_3 = ___trap_thread_block
