#include "compiler.h"
#include "sections.h"
#include "iodevs.h"

	__sdata
	.balign	4

	.globl	__irq_handler_table
__irq_handler_table:

/*
 * HACK: the irqentry table contains a dummy placeholder for IRQ 0 which
 * ends up being in the spot for trap 0.
 */
#define irqhandler_none_0 irqhandler_trap_0

#define IRQ_REVERSE_LIST 1
#define IRQENTRY(name,irqbase,irqn,irqcount)	\
	.long	irqhandler_ ## name ## _ ## irqn

#include "irqtable.h"

	.globl	__trap_handler_table
__trap_handler_table = . - 4		/* Points to trap 0 */

	.long	irqhandler_trap_1
	.long	irqhandler_trap_2
	.long	irqhandler_trap_3
	.long	irqhandler_trap_4
	.long	irqhandler_trap_5
	.long	irqhandler_trap_6
	.long	irqhandler_trap_7
	.long	irqhandler_trap_8
	.long	irqhandler_trap_9
	.long	irqhandler_trap_10
	.long	irqhandler_trap_11
	.long	irqhandler_trap_12
	.long	irqhandler_trap_13
	.long	irqhandler_trap_14
	.long	irqhandler_trap_15
	.long	irqhandler_trap_16
	.long	irqhandler_trap_17
	.long	irqhandler_trap_18
	.long	irqhandler_trap_19
	.long	irqhandler_trap_20
	.long	irqhandler_trap_21
	.long	irqhandler_trap_22
	.long	irqhandler_trap_23
	.long	irqhandler_trap_24
	.long	irqhandler_trap_25
	.long	irqhandler_trap_26
	.long	irqhandler_trap_27
	.long	irqhandler_trap_28
	.long	irqhandler_trap_29
	.long	irqhandler_trap_30
	.long	irqhandler_trap_31

	.long	irqhandler_ctrap_0
	.long	irqhandler_ctrap_1
	.long	irqhandler_ctrap_2
	.long	irqhandler_ctrap_3
	.long	irqhandler_ctrap_4
	.long	irqhandler_ctrap_5
	.long	irqhandler_ctrap_6
	.long	irqhandler_ctrap_7
	.long	irqhandler_ctrap_8
	.long	irqhandler_ctrap_9
	.long	irqhandler_ctrap_10
	.long	irqhandler_ctrap_11
	.long	irqhandler_ctrap_12
	.long	irqhandler_ctrap_13
	.long	irqhandler_ctrap_14
	.long	irqhandler_ctrap_15
	.long	irqhandler_ctrap_16
	.long	irqhandler_ctrap_17
	.long	irqhandler_ctrap_18
	.long	irqhandler_ctrap_19
	.long	irqhandler_ctrap_20
	.long	irqhandler_ctrap_21
	.long	irqhandler_ctrap_22
	.long	irqhandler_ctrap_23
	.long	irqhandler_ctrap_24
	.long	irqhandler_ctrap_25
	.long	irqhandler_ctrap_26
	.long	irqhandler_ctrap_27
	.long	irqhandler_ctrap_28
	.long	irqhandler_ctrap_29
	.long	irqhandler_ctrap_30
	.long	irqhandler_ctrap_31

	.size __irq_handler_table, . - __irq_handler_table
	.type __irq_handler_table, @object
