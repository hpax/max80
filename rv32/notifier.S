#include <asm.h>
#include <irq.h>
#include <thread.h>
#include <sys.h>
#include <ctrap.h>

/*
 * The notifier interface.
 */

/* --- User mode code --- */

begin_func notifier_wait, hot, global
	lr.w	t0, (a0)
	pa.trapaeqz CTRAP_BLOCK_NOTIFIER, t0, a2
	andn	t1, t0, a1
	sc.w	t1, t1, (a0)
	mv	a0, t0
	ret
end_func notifier_wait

begin_func notifier_send, hot, global
	lr.w	t0, (a0)		/* Current notifier bits */
	lw	t1, 8(a0)		/* Waiters need these bits */
	or	t0, t0, a1
	pa.banez t0, a1, .L_unblock
	sc.w	t0, t0, (a0)
	ret

.L_unblock:
	lw	t3, ___runnable
	lw	t2, 4(a0)		/* Get waiters */
	sw	zero, 4(a0)		/* Clear waiters */
	sw	zero, 8(a0)		/* Clear need bits */
	or	t3, t3, t2		/* Wake up ALL waiters */
	sw	t3, ZDATA(___runnable)
	sc.w	t0, t0, (a0)
	csrr	t0, pa.sys_context
	ctz	t3, t3
	pa.trapltu CTRAP_SCHEDULE, t3, t0
	ret
end_func notifier_send

/* --- System mode code --- */

begin_func ___trap_block_notifier, hot, global
	pa.add.xu a2, a0, 4		/* Address of waiter mask */
	lw	a4, 4(a2)		/* Current "need" bits */
	pa.add.xu a3, a2, zero		/* "need" (wakeup) bits */
	or	a3, a3, a4
	sw	a3, 4(a2)		/* Save "need" bits */
	la	a3, notifier_wait	/* Resume at top of notifier_wait() */
	csrw	mepc, a3
	tail	___trap_thread_block
end_func ___trap_block_notifier

	.globl	irqhandler_ctrap_4	/* CTRAP_BLOCK_NOTIFIER */
irqhandler_ctrap_4 = ___trap_block_notifier
