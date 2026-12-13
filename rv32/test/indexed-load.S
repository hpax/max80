/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "test.h"

#if !WITH_Zilx
#error This test requires indexed loads
#endif

	.section ".text.hot","ax"
	.globl __start
__start:
	la	a1, words
	call	check_loads
	la	a1, dram_words
	call	check_loads
	finish	TEST_PASS

check_loads:
	li	a0, 4
	lxw	a2, (a1), a0
	assert_eq a2, 0x55667788
	li	a0, 1
	lxsw	a2, (a1), a0
	assert_eq a2, 0x55667788
	li	a0, 2
	lxhu	a2, (a1), a0
	assert_eq a2, 0x1122
	li	a0, 1
	lxshu	a2, (a1), a0
	assert_eq a2, 0x1122
	add	a1, a1, 8
	li	a0, -4
	lxw	a2, (a1), a0
	assert_eq a2, 0x55667788
	li	a0, -1
	lxsw	a2, (a1), a0
	assert_eq a2, 0x55667788
	ret

	.section ".data","aw"
	.balign 4
words:
	.word 0x11223344, 0x55667788, 0x99aabbcc, 0xddeeff00, 0xdeadbeef

	.section ".dram.rodata","a"
	.balign 4
dram_words:
	.word 0x11223344, 0x55667788, 0x99aabbcc, 0xddeeff00, 0xdeadbeef
