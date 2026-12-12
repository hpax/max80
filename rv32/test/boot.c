/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "test.h"

extern void *memset(void *, int, size_t);
extern void __init_thread(void);
static unsigned char buffer[128];
int32_t ___runnable;

static __attribute__((preserve_none,__noreturn__))
void thread_entry(void *arg)
{
    stop(arg == (void *)0x12345678 ? TEST_PASS : TEST_FAIL);
}

void __hot __start(void)
{
    for (unsigned int alignment = 0; alignment < 4; alignment++) {
	for (unsigned int len = 0; len <= 65; len++) {
	    for (unsigned int i = 0; i < sizeof buffer; i++)
		buffer[i] = 0xa5;
	    unsigned char *dst = buffer + 8 + alignment;
	    if (memset(dst, 0x12345678, len) != dst)
		stop(TEST_FAIL);
	    for (unsigned int i = 0; i < sizeof buffer; i++) {
		unsigned int start = 8 + alignment;
		unsigned char expected = i >= start && i < start + len ?
		    0x78 : 0xa5;
		if (buffer[i] != expected)
		    stop(TEST_FAIL);
	    }
	}
    }

    asm volatile("sw %0, -8(sp); sw %1, -4(sp); li s2, 0"
		 : : "r" (thread_entry), "r" ((void *)0x12345678) : "s2", "memory");
    __init_thread();
    stop(TEST_FAIL);
}
