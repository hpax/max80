#include <sys.h>
#include <sections.h>
#include <thread.h>
#include <irq.h>

	// The code in this file is sensitive to alignment, so
	// don't use compressed instructions (there are very few anyway)
	// .option norvc

	// NULL pointer guard area
	// This needs to be an explicitly allocated section or the binary
	// memory initialization file ends up broken.
	//
	// This also contains a pointer to the ROM area associated
	// with this image. For a non-primary image it is patched to
	// the preferred value.
	//
	// It is equivalent to the C structure:
	// struct {
	//	char _NULL[8];
	//	size_t __dram_checksum;
	//	size_t __rom_offset;
	//	char __datestamp[32];
	// };
	.section ".null","a"
	.globl _NULL
_NULL:
	.space 8
	.type	_NULL, @object
	.size	_NULL, . - _NULL

	.globl __dram_checksum
__dram_checksum:
	.long	0			/* Filled in post-link */
	.type __dram_checksum, @object
	.size __dram_checksum, . - __dram_checksum

	.globl __rom_offset
__rom_offset:
	.long	ROM_OFFSET
	.type	__rom_offset, @object
	.size	__rom_offset, . - __rom_offset

	.globl __datestamp
__datestamp:
	.fill	32, 0
	.type	__datestamp, @object
	.size	__datestamp, . - __datestamp

	// The linker will always assign this to _PC_RESET
	.section ".init.reset","ax"
	.globl ___reset
___reset:
	rdtime	s8			/* Record timer at reset */
	j	__start
	.type ___reset, @function
	.size ___reset, . - ___reset

	.section ".init.debug","ax"
	.globl	___debug
___debug:
	j	__debug
	.type ___debug, @function
	.size ___debug, . - ___debug

	.section ".text.hot","ax"
	.globl __start
	.balign 4
__start:
	csrw	mie, zero		/* Disable all interrupts */
	la	sp, ___irqstack_top	/* Running in machine mode */
	pa.lai	gp, __global_pointer$	/* Don't use la here! */

	/* Clear low .sbss and .bss */
	la	a0, __BSS_START__
	la	a2, __BSS_END__
	li	a1, 0
	sub	a2, a2, a0
	call	memset

	/* Save the zero time stamp */
	sw	s8, time_zero, t0

	/* Point machine context s0 at __trap_handler_table */
	la	R_IRQ_TABLE, __trap_handler_table

	/* Invoke early initialization C code in machine mode */
	call	early_init
	/* Returns: a0 = the context ID for the main thread */

	/*
	 * Set up gp, tp, sp for all user threads.
	 */
	la	a1, ___stacks
	li	a2, THREADS
	li	a3, 1
1:	csrw	pa.user_context, a3
	pa.add.ux tp, a1, TCB_SIZE
	add	a1, a1, STACK_SIZE
	pa.add.ux sp, a1, zero
	pa.add.ux gp, gp, zero
	add	a3, a3, 1
	bleu	a3, a2, 1b

	/* Prepare to execute the main thread */
	csrw	pa.user_context, a0
	pa.add.xu tp, tp, zero
	la	a1, __run_main
	li	a2, 0
	call	launch_thread

	/* And go to user mode... */
	j	__return_to_user

	.type	__start, @function
	.size	__start, . - __start

	.balign	4
__run_main:
	call	init
	call	_main
	tail	exit

	.type	__run_main, @function
	.size	__run_main, . - __run_main

	__sbss
	.balign 4
	.globl time_zero
time_zero:
	.space 4
	.type time_zero, @object
	.size time_zero, . - time_zero

	// Stack definition
	.section ".stack","aw",@nobits
	.balign 4
	.globl __irqstack_bottom
___irqstack:
	.space IRQSTACK_SIZE
	.type ___irqstack, @object
	.size ___irqstack, IRQSTACK_SIZE

	.globl ___irqstack_top
___irqstack_top:

	.balign 4
	.globl ___stacks
___stacks:
	.space THREADS * STACK_SIZE
	.type ___stacks, @object
	.size ___stacks, THREADS * STACK_SIZE

___stack     = ___stacks + (MAIN_THREAD - 1) * STACK_SIZE
___stack_top = ___stack  + STACK_SIZE
