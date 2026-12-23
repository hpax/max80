/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <asm.h>
#include <irq.h>
#include <thread.h>
#include <sys.h>
#include <ctrap.h>

/*
 * The part of the mutex/semaphore code that is executed in user mode
 */

begin_func sem_try_down, very.hot, global
	lr.w	t1, (a0)
	srli	t0, t1, 31
	add	t1, t1, t0
	sc.w	a0, t1, (a0)
	mv	a0, t0
	ret
end_func sem_try_down

begin_func sem_down, very.hot, global
	lr.w	t1, (a0)
	pa.trapge CTRAP_BLOCK_SEM, t1, zero	/* Contended? */
	add	t1, t1, 1		/* No, just claim a free slot */
	sc.w	a0, t1, (a0)		/* a0 <- 0 */
	ret
end_func sem_down

begin_func sem_up, very.hot, global
	lr.w	t0, (a0)		/* Waiter/count */
	lw	t1, ___runnable		/* (dead cycle) */
	bgtz	t0, 1f			/* At least one waiter */
	add	t0, t0, -1		/* Decrement count (= free slot) */
	sc.w	a0, t0, (a0)		/* Save count and unlock, a0 <- 0 */
	ret

1:
	/* At least one task to wake up */
	ctz	t2, t0			/* Lowest waiter in the mask */
	bclr	t0, t0, t2		/* Remove it from the mask */
	bset	t1, t1, t2		/* Add it to the runnable set */
	sw	t1, ZDATA(___runnable)
	csrr	t3, pa.sys_context	/* Never wait in system mode! */
	sc.w	a0, t0, (a0)		/* Update waiter mask and unlock */
	pa.trapltu CTRAP_YIELD, t2, t3
	ret
end_func sem_up

begin_func rmutex_try_get, very.hot, global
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

begin_func rmutex_get, very.hot, global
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

begin_func rmutex_put, very.hot, global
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
	lw	a0, ___runnable
	bclr	t2, t2, t0		/* Remove from waiters */
	bset	a0, a0, t0		/* Make runnable */
	sw	a0, ZDATA(___runnable)
	sc.w	a0, t2, (t1)		/* Update waiter mask, unlock */
	pa.trapltu CTRAP_YIELD, t0, t3	/* Schedule if needed */
	ret
end_func rmutex_put

/*
 * Common code for recsuming from block or yield trap
 */
begin_func __thread_yield_resume, hot, global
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
	csrr	a3, cycle
	pa.add.ux t0, a3, zero		/* Suspend start time in user t0 */
	la	a3, __thread_yield_resume	/* Restart address */
	tail	___trap_thread_block
end_func ___trap_block_sem

/*
 * rmutex_get() triggered blocking
 */
begin_func ___trap_block_rmutex, hot, global
	pa.add.xu a2, a0, 4		/* Waiter mask */
	csrr	a3, cycle
	pa.add.ux t0, a3, zero		/* Suspend start time in user t0 */
	la	a3, __thread_yield_resume	/* Restart address */
	tail	___trap_thread_block
end_func ___trap_block_rmutex

begin_func ___trap_thread_block, hot, global
	/*
	 * On entry:
	 * sys  R_IRQ_EVENT = block type (MCAUSE)
	 * sys  R_IRQ_USER_CONTEXT = user context
	 * sys  a2 = waiter mask pointer
	 * sys  a3 = resume address
	 * sys  tp = user tp
	 */
	csrw	mepc, a3
	sb	R_IRQ_EVENT, TCB_BLKTYPE(tp)
	lw	a3, ___runnable
	lw	a4, (a2)		/* Waiter mask */
	bclr	a3, a3, R_IRQ_USER_CONTEXT
	sw	a3, ZDATA(___runnable)
	bset	a4, a4, R_IRQ_USER_CONTEXT
	sw	a4, (a2)
	ret
end_func ___trap_thread_block

/* Yield to higher priority thread, set up for __thread_yield_resume */
begin_func ___trap_thread_yield, hot, global
	csrr	a2, cycle
	pa.add.ux t0, a2, zero		/* Suspend start time in user t0 */
	la	a3, __thread_yield_resume	/* Restart address */
	csrw	mepc, a3
	ret
end_func ___trap_thread_yield

	.globl	irqhandler_ctrap_1	/* CTRAP_YIELD */
irqhandler_ctrap_1 = ___trap_thread_yield
	.globl	irqhandler_ctrap_2	/* CTRAP_BLOCK_SEM */
irqhandler_ctrap_2 = ___trap_block_sem
	.globl	irqhandler_ctrap_3	/* CTRAP_BLOCK_RMUTEX */
irqhandler_ctrap_3 = ___trap_block_rmutex

	/* Alias names for newlib locking */
	.globl	__retarget_lock_try_acquire
__retarget_lock_try_acquire		= sem_try_down
	.globl	__retarget_lock_acquire
__retarget_lock_acquire			= sem_down
	.globl	__retarget_lock_release
__retarget_lock_release			= sem_up

	.globl	__retarget_lock_try_acquire_recursive
__retarget_lock_try_acquire_recursive	= rmutex_try_get
	.globl	__retarget_lock_acquire_recursive
__retarget_lock_acquire_recursive	= rmutex_get
	.globl	__retarget_lock_release_recursive
__retarget_lock_release_recursive	= rmutex_put
