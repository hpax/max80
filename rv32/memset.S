#include "sections.h"

	__text_hot
	.balign 4
	.globl bzero
bzero:
	mv a2,a1
	xor a1,a1,a1
	j __memset_common

	.type bzero,@function
	.size bzero,. - bzero

	.balign 4
	.globl memset
memset:
	zext.b a1,a1
	sll t0,a1,16
	or t0,t0,a1
	sll a1,t0,8
	or a1,a1,t0
__memset_common:
	mv a3,a0
	beqz a2,.L_empty

	and t0,a3,1
	beqz t0,1f
	sb a1,(a3)
	add a3,a3,1
	add a2,a2,-1
	bleu a2,t0,7f
1:

	and t0,a3,2
	beqz t0,3f
	sh a1,(a3)
	add a3,a3,2
	add a2,a2,-2
	bleu a2,t0,6f
3:
	add a4,a3,a2
	and a4,a4,~3
	and t1,a2,7 << 2
	beqz t1,8f
	sub t1,zero,t1
	add a3,a3,t1

	sra t1,t1,1
	.option push
	.option norelax
	jr %lo(5f)(t1)
	.option pop
	.balign 4
4:
	c.sw a1,0(a3)
	c.sw a1,4(a3)
	c.sw a1,8(a3)
	c.sw a1,12(a3)
	c.sw a1,16(a3)
	c.sw a1,20(a3)
	c.sw a1,24(a3)
	c.sw a1,28(a3)
5:
	add a3,a3,32
8:
	bltu a3,a4,4b
6:
	and t0,a2,2
	beqz t0,7f
	sh a1,(a3)
	add a3,a3,1
7:
	and a2,a2,1
	beqz a2,.L_empty
	sb a1,(a3)
.L_empty:
	ret

	.type memset,@function
	.size memset,. - memset
