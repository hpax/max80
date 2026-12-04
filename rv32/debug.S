#include "compiler.h"
#include "sections.h"
#include "picorv32.h"
#include "ioregs.h"

	// Debug functions to read and write user registers from machine
	// mode by register number.
	// This assumes that the .rwtext region is in TCM, otherwise
	// cbo.clean instructions have to be added.

	.pushsection ".rwtext.rdureg","ax"
	.globl	rdureg
	.balign 4
rdureg:
	pa.lai	a3, 1f
	lw	a2, 8(a3)		// pa.add.xu a0, zero, zero
	andi	a0, a0, 31		// Register number
	slli	a0, a0, 15		// rs1
	or	a2, a2, a0
	sw	a2, (a3)
	fence.i
	.balign	4
	.option push
	.option norvc
1:
	nop
	ret
	pa.add.xu	a0, zero, zero
	.option	pop
	.type rdureg, @function
	.size rdureg, . - rdureg
	.popsection

	.pushsection ".rwtext.wrureg","ax"
	.globl	wrureg
	.balign 4
wrureg:
	pa.lai	a3, 1f
	lw	a2, 8(a3)		// pa.add.ux zero, a1, zero
	andi	a0, a0, 31		// Register number
	slli	a0, a0, 7		// rd
	or	a2, a2, a0
	sw	a2, (a3)
	fence.i
	.balign	4
	.option push
	.option norvc
1:
	nop
	ret
	pa.add.ux zero, a1, zero
	.option	pop
	.type wrureg, @function
	.size wrureg, . - wrureg
	.popsection
