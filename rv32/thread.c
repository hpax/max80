#include <sys.h>
#include <thread.h>
#include <string.h>
#include <errno.h>
#include <macros.h>
#include <myriscv/lrsc.h>

extern noreturn void __init_thread(void);
_Thread_local int errno;
int32_t ___runnable;

static void unblock_thread(task_t id)
{
    uint32_t runmask = _lr_w(&___runnable);
    runmask |= 1U << id;
    _sc_w(&___runnable, runmask);
    if (id < this_context())
	__builtin_riscv_trapn(CTRAP_SCHEDULE);
}

/* This is __hot because it is used before DRAM is usable */
__hot void launch_thread(task_t id, thread_init_func func, void *pvt)
{
    struct thread_tcb *tcb = thread_tcb(id);
    uintptr_t *sp = (uintptr_t *)((char *)tcb + STACK_SIZE);

    memset(tcb, 0, STACK_SIZE);
    tcb->stack = sp;
    tcb->mepc  = (uintptr_t)__init_thread;

    sp[-2] = (uintptr_t)func;
    sp[-1] = (uintptr_t)pvt;

    unblock_thread(id);
}
