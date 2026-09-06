	.section ".text.hot.memcpy","ax"

	.balign 4
	.globl	mempcpy
mempcpy:
	mv	a3, a0
	add	a0, a0, a2
	j	__memxcpy
	.type mempcpy, @function
	.size mempcpy, . - mempcpy

	.balign 4
	.globl	memcpy
memcpy:
	mv	a3, a0
	.type memcpy, @function
	.size memcpy, . - memcpy

	.globl	__memxcpy
__memxcpy:
	or	a5, a3, a1
	or	a5, a5, a2
	andi	a5, a5, 3
	bnez	a5, __memxcpy_bytewise

	.type	__memxcpy, @function
	.size	__memxcpy, . - __memxcpy

	.globl __memxcpy_aligned
__memxcpy_aligned:
	li	t1, 32
	add	a4, a3, a2
	andi	a2, a2, 7 << 2
	beqz	a2, 2f
	sub	a2, zero, a2
	add	a1, a1, a2
	add	a3, a3, a2
	.option push
	.option	norelax
	jr	a2, %lo(1f)
	.option	pop

	.balign	4
3:
	c.lw	a5, 0(a1)
	c.sw	a5, 0(a3)
	c.lw	a5, 4(a1)
	c.sw	a5, 4(a3)
	c.lw	a5, 8(a1)
	c.sw	a5, 8(a3)
	c.lw	a5, 12(a1)
	c.sw	a5, 12(a3)
	c.lw	a5, 16(a1)
	c.sw	a5, 16(a3)
	c.lw	a5, 20(a1)
	c.sw	a5, 20(a3)
	c.lw	a5, 24(a1)
	c.sw	a5, 24(a3)
	c.lw	a5, 28(a1)
	c.sw	a5, 28(a3)
1:
	add	a1, a1, t1
	add	a3, a3, t1
2:
	bltu	a3, a4, 3b

.L_empty:
	ret

	.type	__memxcpy_aligned, @function
	.size	__memxcpy_aligned, . - __memxcpy_aligned

	//
	// These can be used by I/O devices that need bytewise access
	//
	.balign 4
memcpy_bytewise:
	mv	a3, a0

	.type	memcpy_bytewise, @function
	.size	memcpy_bytewise, . - memcpy_bytewise

	// No .balign 4
__memxcpy_bytewise:
	li	t1, 8
	add	a4, a3, a2
	and	a2, a2, 7
	beqz	a2, 2f
	sub	a2, zero, a2
	add	a1, a1, a2
	add	a3, a3, a2
	sll	a2, a2, 3
	.option push
	.option norelax
	jr	a2,%lo(1f)
	.option pop

	.balign	4
3:
	lbu	a5, 0(a1)
	sb	a5, 0(a3)
	lbu	a5, 1(a1)
	sb	a5, 1(a3)
	lbu	a5, 2(a1)
	sb	a5, 2(a3)
	lbu	a5, 3(a1)
	sb	a5, 3(a3)
	lbu	a5, 4(a1)
	sb	a5, 4(a3)
	lbu	a5, 5(a1)
	sb	a5, 5(a3)
	lbu	a5, 6(a1)
	sb	a5, 6(a3)
	lbu	a5, 7(a1)
	sb	a5, 7(a3)
1:
	add	a1, a1, 8
	add	a3, a3, 8
2:
	bltu	a3, a4, 3b
	ret

	.type	__memxcpy_bytewise, @function
	.size	__memxcpy_bytewise, . - __memxcpy_bytewise
