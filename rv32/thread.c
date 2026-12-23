/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <compiler.h>
#include <common.h>
#include <sections.h>
#include <sys.h>
#include <thread.h>
#include <string.h>
#include <errno.h>
#include <macros.h>
#include <riscv.h>
#include <ctrap.h>
#include <semaphore.h>
#include <console.h>

extern noreturn void __init_thread(void);
_Thread_local int errno;
__sbss int32_t ___runnable;

static inline void unblock_thread(task_t id)
{
    uint32_t runmask = _lr_w(&___runnable);
    runmask |= 1U << id;
    _sc_w(&___runnable, runmask);
    if (id < this_context())
	ctrap(CTRAP_SCHEDULE);
}

__early void launch_thread(task_t id, thread_init_func func, void *pvt)
{
    const size_t tdata_size = __tdata_end - __tdata_start;
    struct thread_tcb *tcb = thread_tcb(id);
    uintptr_t *sp = ___thread_stacks[id].top;
    const size_t stack_size = (char *)sp - (char *)tcb;

    /* Clear the whole stack, just in case */
    memset(tcb, 0, stack_size);
    if (tdata_size)
	memcpy(tcb+1, __tdata_start, tdata_size);

    tcb->stack = sp;
    tcb->mepc  = (uintptr_t)__init_thread;

    sp[-2] = (uintptr_t)func;
    sp[-1] = (uintptr_t)pvt;

    unblock_thread(id);

#if THREAD_START_DIAGNOSTICS
    con_puts(hotstr("Starting thread "));
    con_putc('0' + id);
    con_puts(hotstr(", runnable "));
    con_print_hex(___runnable);
    con_putc('\n');
#endif
}

#if THREAD_START_DIAGNOSTICS
__early void init_thread_msg(void)
{
    con_puts(hotstr("Running thread "));
    con_putc('0' + this_context());
    con_putc('\n');
}
#endif
