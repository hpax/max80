#include <sys.h>
#include <sections.h>
#include <thread.h>
#include <irq.h>

	.section ".text.hot","ax"
	.globl __debug
	.balign 4
__debug:
	// The debug context uses stack 1 as if it were a thread for now
	la	sp, ___stacks + STACK_SIZE
	// Actually do something here
	dret

	.type __debug, @function
	.size __debug, . - __debug
