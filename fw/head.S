#include "sys.h"

	// The linker ensures that section .init is first
	.section ".init","ax"
	.org 0
	.globl _reset
_reset:
	li sp,SRAM_SIZE
	j _start

	.org 0x10
	.globl _irq
_irq:
	j _die		// Nothing for now

	.globl _die
	.globl _exit
	.globl exit
exit:
_exit:
_die:
	j _die
