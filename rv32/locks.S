#include <asm.h>
#include <irq.h>
#include <thread.h>
#include <sys.h>
#include <ctrap.h>

/*
 * The part of the mutex/semaphore code that is executed in user mode
 */
begin_func sem_down, hot, global
	lr.w	a1, (a0)
	pa.trapge CTRAP_BLOCK_SEM, a1, zero	/* Contended? */
	add	a1, a1, 1		/* No, just claim a free slot */
	sc.w	a0, a1, (a0)		/* a0 <- 0 */
	ret
end_func sem_down

begin_func sem_up, hot, global
	lr.w	t0, (a0)		/* Waiter/count */
	lw	t1, __runnable		/* (dead cycle) */
	bgtz	t0, 1f			/* At least one waiter */
	add	t0, t0, -1		/* Decrement count (= free slot) */
	sc.w	a0, t0, (a0)		/* Save count and unlock, a0 <- 0 */
	ret

1:
	/* At least one task to wake up */
	ctz	t2, t0			/* Lowest waiter in the mask */
	bclr	t0, t0, t2		/* Remove it from the mask */
	bset	t1, t1, t2		/* Add it to the runnable set */
	sw	t1, __runnable, t3
	csrr	t3, pa.sys_context	/* Never wait in system mode! */
	sc.w	a0, t0, (a0)		/* Update waiter mask and unlock */
	pa.trapltu CTRAP_YIELD, t2, t3
	ret
end_func sem_up

begin_func rmutex_try_get, hot, global
	lr.w	t1, (a0)
	csrr	t0, pa.user_context
	bnez	t1, 1f			/* Zero if completely idle */
2:	sc.w	zero, t0, (a0)		/* Claim the mutex */
	li	a0, 1			/* Successful */
	ret
1:
	li	t3, -32
	andn	t2, t1, t3		/* Mask out the owner */
	xor	t2, t2, t0		/* Same as user_context? */
	czero.nez t3, t3, t2
	sub	t1, t1, t3		/* +32 if ours, otherwise +0 */
	sc.w	zero, t1, (a0)
	snez	a0, t3			/* Success if ours */
	ret
end_func rmutex_try_get

begin_func rmutex_get, hot, global
	lr.w	t1, (a0)
	csrr	t0, pa.user_context
	bnez	t1, 1f			/* Zero if completely idle */
	sc.w	a0, t0, (a0)		/* Claim the mutex (a0 <- 0) */
	ret

	.balign 4
1:	/* Not idle */
	and	t2, t1, 31		/* Owner mask */
	pa.trapne CTRAP_BLOCK_RMUTEX, t0, t2
	add	t1, t1, 32		/* Mine, increase count */
	sc.w	a0, t1, (a0)
	ret
end_func rmutex_get

begin_func rmutex_put, hot, global
	/*
	 * Read the owner/count element. This doesn't need to be locked:
	 * either this thread already owns the mutex, or we will take
	 * no action.
	 */
	lw	t0, (a0)
	csrr	t1, pa.user_context
	/* Verify that this mutex was held by this thread! */
	and	t2, t0, 31		/* Owner mask */
	pa.trapne CTRAP_BAD_RMUTEX_PUT, t1, t2
	add	t0, t0, -32		/* Reduce count */
	bltz	t0, 2f			/* Was this the last one? */
	sw	t0, (a0)		/* No, just update the count */
	li	a0, 0			/* Didn't sleep */
	ret

2:
	add	t1, a0, 4		/* Waiter mask pointer */
	lr.w	t2, (t1)		/* Get waiter mask and lock */
	csrr	t3, pa.sys_context	/* Don't suspend in machine mode! */
	bnez	t2, 3f			/* Processes waiting? */
	/* No waiters */
	sc.w	a0, t2, (a0)		/* Clear owner, unlock, a0 <- 0 */
	ret

3:
	ctz	t0, t2			/* Lowest waiter */
	sw	t0, (a0)		/* Make it the owner (count = 0) */
	lw	a0, __runnable
	bclr	t2, t2, t0		/* Remove from waiters */
	bset	a0, a0, t0		/* Make runnable */
	sw	a0, __runnable, t4	/* t4 isn't actually used here!! */
	sc.w	a0, t2, (t1)		/* Update waiter mask, unlock */
	pa.trapltu CTRAP_YIELD, t3, t0	/* Schedule if needed */
	ret
end_func rmutex_put

/*
 * Common code for recsuming from block or yield trap
 */
begin_func __thread_yield_resume, hot, global
	sb	zero, TCB_BLKTYPE(tp)	/* Mark as not blocked */
	csrr	a0, cycle
	sub	a0, a0, t0		/* t0 = saved sleep start time */
	ret
end_func __thread_yield_resume

/* ------------------------------------------------------------------
 * Machine mode code
 * ------------------------------------------------------------------ */

/*
 * sem_down() triggered blocking
 */
begin_func ___trap_block_sem, hot, global
	pa.add.xu a2, a0, zero		/* Waiter mask */
	j ___trap_thread_block
end_func ___trap_block_sem

/*
 * rmutex_get() triggered blocking
 */
begin_func ___trap_block_rmutex, hot, global
	pa.add.xu a2, a0, 4		/* Waiter mask */
	j ___trap_thread_block
end_func ___trap_block_rmutex

begin_func ___trap_thread_block, hot
	/*
	 * On entry:
	 * sys  a0 = block type (MCAUSE)
	 * sys  a1 = user context
	 * sys  a2 = waiter mask pointer
	 * sys  tp = user tp
	 *
	 * Expected on exit (via ___thread_block_yield_resume)
	 * user t0 = time sleep entered
	 */
	sb	a0, TCB_BLKTYPE(tp)	/* Blocking reason/object type */
	lw	a3, __runnable
	lw	a4, (a2)		/* Waiter mask */
	bclr	a3, a3, a1		/* Remove self from runnable set */
	sw	a3, __runnable, t1
	bset	a4, a4, a1		/* Add self to waiter set */
	sw	a4, (a2)
	tail	__trap_thread_yield
end_func ___trap_thread_block

/* Yield to higher priority thread */
begin_func ___trap_thread_yield, hot, global
	csrr	a2, cycle
	pa.add.ux t0, a2, zero		/* Suspend start time in user t0 */
	la	a2, __thread_yield_resume	/* Restart address */
	csrw	mepc, a2
	ret
end_func ___trap_thread_yield

	.globl	irqhandler_ctrap_1	/* CTRAP_YIELD */
irqhandler_ctrap_1 = ___trap_thread_yield
	.globl	irqhandler_ctrap_2	/* CTRAP_BLOCK_SEM */
irqhandler_ctrap_2 = ___trap_block_sem
	.globl	irqhandler_ctrap_3	/* CTRAP_BLOCK_RMUTEX */
irqhandler_ctrap_3 = ___trap_thread_rmutex
