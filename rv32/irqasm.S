#include <compiler.h>
#include <sections.h>
#include <ioregs.h>
#include <thread.h>

	// The IRQ dispatch code is written in assembly to make
	// better use of the register bank switching: can simply
	// use the saved registers here, no saving needed.

	.pushsection ".init.irq","ax"
	.balign 4
	.option push
	.option	norvc		/* Only messes up the alignment */
	.globl _irq
	/* s11 -> __trap_handler_table */
_irq:
	csrr	a1, mcause	/* Check what event it was */
	bclr	a0, a2, 31	/* Clear the interrupt bit -> argument*/
	pa.cneg	a1, a0, a2	/* Negate if it is an interrupt */
.L_from_idle:

	lxsw	ra, (s11), a1	/* Get table entry */
	csrr	a1, pa.user_context	/* Dead cycle, use it for something */
	jalr	ra		/* Run the handler */
	.option	pop

	.globl	__return_to_user
__return_to_user:
	lw	a0, ___runnable
	csrr	a1, pa.user_context
	ctz	a2, a0			/* Lower number runnable task? */
	bne	a2, a1, rtu_schedule
	mret

	.balign 4
rtu_schedule:
	beqz	a0, rtu_idle
	csrr	a1, mepc
	sw	a1, TCB_MEPC(tp)
	csrw	pa.user_context, a2
	pa.add.xu tp, tp, zero		/* tp always points to the user tcb */
	lw	a1, TCB_MEPC(tp)
	lw	a2, TCB_RESUME(tp)
	csrw	mepc, a1
	bnez	a2, rtu_resume_hook
	mret

	.balign 4
rtu_resume_hook:
	sw	zero, TCB_RESUME(tp)	/* Don't call again unless re-armed */
	jalr	ra, (a2)
	mret

	/*
	 * Nothing runnable at all. Special-casing this avoids having
	 * to burn a whole user context on a dedicated idle task if
	 * it would do nothing.
	*/
rtu_idle:
	csrr	a1, mie			/* Get enabled interrupts */
	not	a2, a1			/* <- disabled interrupt mask */
	pa.wfi	a0, a2			/* Wait for an enabled interrupt */
	and	a0, a0, a1		/* Enabled interrupts only */
	ctz	a0, a0			/* Highest priority enabled irq */
	bset	a1, zero, a0
	csrw	mip, a1			/* Ack the interrupt */
	neg	a1, a0
	j	.L_from_idle

	.type _irq, @function
	.size _irq, . - _irq
