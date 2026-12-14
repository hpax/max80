/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <compiler.h>
#include <sections.h>
#include <ioregs.h>
#include <thread.h>
#include <irq.h>
#include <asm.h>

	// The IRQ dispatch code is written in assembly to make
	// better use of the register bank switching: can simply
	// use the saved registers here, no saving needed.

begin_func _irq, section=.init.irq, global
	.cfi_signal_frame
	.cfi_return_column 64	/* Return address = mepc */
	.option push
	.option	norvc		/* Only messes up the alignment */
	csrr	a1, mcause		/* Check what event it was */
	bclr	R_IRQ_EVENT, a1, 31	/* Clear the interrupt bit -> argument*/
	pa.cneg	a1, a1, R_IRQ_EVENT	/* Negate if it is an interrupt */
___irq_from_idle:
	lxsw	ra, (R_IRQ_TABLE), a1

	/* Dead cycle, use it for something */
	csrr	R_IRQ_USER_CONTEXT, pa.user_context

	jalr	ra		/* Run the handler */
	.option	pop

	.globl	__return_to_user
__return_to_user:
	lw	a0, ___runnable
	csrr	a1, pa.user_context
	ctz	a2, a0			/* Lower number runnable task? */
	bne	a2, a1, 1f
	mret
1:	j	___schedule
end_func _irq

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

	.globl irqhandler_ctrap_4
irqhandler_ctrap_4 = __advance_mepc	/* CTRAP_SCHEDULE */

begin_func ___schedule, hot, global
	.cfi_signal_frame
	.cfi_return_column 64	/* Return address = mepc */
	beqz	a0, ___idle_loop
	csrr	a1, mepc
	sw	a1, TCB_MEPC(tp)
	csrw	pa.user_context, a2
	pa.add.xu tp, tp, zero		/* tp always points to the user tcb */
	lw	a1, TCB_MEPC(tp)
	lw	a2, TCB_RESUME(tp)
	csrw	mepc, a1
	bnez	a2, ___run_resume_hook
	mret

	.balign 4
___run_resume_hook:
	sw	zero, TCB_RESUME(tp)	/* Don't call again unless re-armed */
	jalr	ra, (a2)
	mret

	/*
	 * Nothing runnable at all. Special-casing this avoids having
	 * to burn a whole user context on a dedicated idle task if
	 * it would do nothing.
	*/
	.balign 4
___idle_loop:
	csrr	a1, mie			/* Get enabled interrupts */
	not	a2, a1			/* <- disabled interrupt mask */
	pa.wfi	a0, a2			/* Wait for an enabled interrupt */
	and	a0, a0, a1		/* Enabled interrupts only */
	ctz	a0, a0			/* Highest priority enabled irq */
	mv	R_IRQ_EVENT, a0
	bset	a1, zero, a0
	csrw	mip, a1			/* Ack the interrupt */
	neg	a1, a0
	j	___irq_from_idle
end_func ___schedule
