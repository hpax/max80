/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <compiler.h>
#include <sections.h>
#include <ioregs.h>
#include <thread.h>
#include <irq.h>
#include <asm.h>
#include <riscv.h>
#include <sys.h>

	/*
	 * Only MAIN_THREAD waits on this event. Machine context cannot be
	 * preempted, so notify it without a semaphore call or stack traffic.
	 */
	.macro wake_main
	lw	t0, ZDATA(___main_pending)
	bnez	t0, .L_main_notified\@
	li	t0, 1
	sw	t0, ZDATA(___main_pending)
	lw	t0, ZDATA(___main_event)
	bgtz	t0, .L_main_waiting\@
	li	t0, -1
	sw	t0, ZDATA(___main_event)
	j	.L_main_notified\@
.L_main_waiting\@:
	sw	zero, ZDATA(___main_event)
	lw	t0, ZDATA(___runnable)
	ori	t0, t0, 1 << MAIN_THREAD
	sw	t0, ZDATA(___runnable)
.L_main_notified\@:
	.endm

	// The IRQ dispatch code is written in assembly to make
	// better use of the register bank switching: can simply
	// use the saved registers here, no saving needed.

begin_func_simple _irq, section=.init.irq, global
	cfi_enter_m

	.option push
	.option	norvc		/* Only messes up the alignment */
	csrr	a1, mcause		/* Check what event it was */
	bclr	R_IRQ_EVENT, a1, 31	/* Clear the interrupt bit -> argument*/
	pa.cneg	a1, a1, R_IRQ_EVENT	/* Negate if it is an interrupt */
	/* Fall through */
end_func _irq

begin_func_simple ___irq_from_idle, section=.init.irq
	cfi_enter_m
	lxsw	ra, (R_IRQ_TABLE), a1

	/* Dead cycle, use it for something */
	csrr	R_IRQ_USER_CONTEXT, pa.user_context

	jalr	ra		/* Run the handler */
	csrr	t0, mcause
	bgez	t0, 1f
	wake_main
1:
	.option	pop
	/* Fall through */
end_func _irq

begin_func_simple __return_to_user, section=.init.irq, global
	cfi_enter_m
	lw	a0, ___runnable
	csrr	a1, pa.user_context
	ctz	a2, a0			/* Lower number runnable task? */
	bne	a2, a1, 1f
	mret
1:	j	___schedule
end_func __return_to_user

begin_func_simple ___schedule, hot, global
	cfi_enter_m		/* Tailcalled from _irq, same convention */
	beqz	a0, .L_idle_loop
	csrr	a1, mepc
	sw	a1, TCB_MEPC(tp)
	/* return pointer (pc) stored in TCB_MEPC(user_tp) */
	.cfi_escape 0x10, 0x40, 0x04, 0x92, 0x84, 0x1c, 0x70
	csrw	pa.user_context, a2
	pa.add.xu tp, tp, zero		/* sys tp <- user tp */
	lw	a1, TCB_MEPC(tp)
#if 0
	lw	a2, TCB_RESUME(tp)
#endif
	sb	zero, TCB_BLKTYPE(tp)	/* not blocked */
	csrw	mepc, a1
	.cfi_register DWARF_pc, DWARF_upc
#if 0
	bnez	a2, .L_run_resume_hook
#endif
	mret

#if 0
	.balign 4
.L_run_resume_hook:
	sw	zero, TCB_RESUME(tp)	/* Don't call again unless re-armed */
	jalr	ra, (a2)
	mret
#endif

	/*
	 * Nothing runnable at all. Special-casing this avoids having
	 * to burn a whole user context on a dedicated idle task if
	 * it would do nothing.
	*/
	.balign 4
.L_idle_loop:
	csrr	a1, mie			/* Get enabled interrupts */
	not	a2, a1			/* <- disabled interrupt mask */
1:	pa.wfi	a0, a2			/* Wait for an enabled interrupt */
	and	a0, a0, a1		/* Enabled interrupts only */
	beqz	a0, 2f
	ctz	R_IRQ_EVENT, a0		/* Highest priority enabled irq */
	bset	a1, zero, R_IRQ_EVENT
	csrw	mip, a1			/* Ack the interrupt */
	wake_main
	neg	a1, R_IRQ_EVENT
	j	___irq_from_idle
2:	j	1b
end_func ___schedule

/*
 * Advance mepc past the trapping instruction. This relies on the MyRISCV
 * feature that bit 0 is set for a 32-bit instruction.
 */
begin_func __advance_mepc, hot, global
	csrr	a0, mepc
	add	a0, a0, 3
	and	a0, a0, ~1
	csrw	mepc, a0
	ret
end_func irqhandler_ctrap_4

	.globl irqhandler_ctrap_0
irqhandler_ctrap_0 = __advance_mepc	/* CTRAP_SCHEDULE */
