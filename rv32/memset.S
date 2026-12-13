/*
 * Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
 *
 * memset() for MyRISCV.
 *
 * Sequential stores may remain unaligned: the load/store unit combines
 * their overlapping bus fragments when possible.
 */
#include <asm.h>

begin_func memset, hot, global
	pa.packb a1, a1, a1
	mv	a5, a0
	and	a3, a2, ~15
	beqz	a3, .L_tail
	add	a3, a3, a5

	.balign	4
.L_word_loop:
	sw	a1,   (a5)
	sw	a1,  4(a5)
	sw	a1,  8(a5)
	sw	a1, 12(a5)
	add	a5, a5, 16
	bltu	a5, a3, .L_word_loop

.L_tail:
	and	a2, a2, 15
	bnez	a2, 1f
	ret
1:
	and	a3, a2, 0xc
	beqz	a3, 2f
	add	a3, a3, a5
3:
	sw	a1, (a5)
	addi	a5, a5, 4
	bltu	a5, a3, 3b
	and	a2, a2, 3
2:
	bnez	a2, 4f
	ret
4:
	add	a2, a2, a5
5:
	sb	a1, (a5)
	add	a5, a5, 1
	bltu	a5, a2, 5b
	ret
end_func memset
