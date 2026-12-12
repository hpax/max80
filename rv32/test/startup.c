/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "test.h"
#undef CTX_DEBUG
#include "common.h"
#include "sys.h"
#include "thread.h"

static IRQHANDLER_DEF(failed)
{
    stop(TEST_FAIL);
}

irqhandler_t __trap_handler_table[32] = {
    [0 ... 31] = failed
};

__early __attribute__((preserve_none)) unsigned int early_init(void)
{
    if (this_context() != CTX_MACHINE)
	stop(TEST_FAIL);
    /* Reset MEPC is unspecified; reproduce the hardware's zero target. */
    asm volatile("csrw mepc, zero");
    return MAIN_THREAD;
}

__early __attribute__((preserve_none)) void init(void)
{
    struct thread_tcb *tp;
    asm("mv %0, tp" : "=r" (tp));
    if (this_context() != MAIN_THREAD ||
	tp != thread_tp(MAIN_THREAD))
	stop(TEST_FAIL);
    stop(TEST_PASS);
}

__attribute__((preserve_none)) int _main(void)
{
    stop(TEST_FAIL);
}

__early void exit(int status __unused)
{
    stop(TEST_FAIL);
}

__early void __debug(void)
{
    stop(TEST_FAIL);
}
