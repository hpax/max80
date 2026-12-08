#include <compiler.h>
#include <sections.h>
#include <sys.h>
#include <thread.h>
#include <string.h>
#include <errno.h>
#include <macros.h>
#include <myriscv/lrsc.h>
#include <common.h>

extern noreturn void __init_thread(void);
_Thread_local int errno;
__sbss int32_t ___runnable;

static inline void unblock_thread(task_t id)
{
    uint32_t runmask = _lr_w(&___runnable);
    runmask |= 1U << id;
    _sc_w(&___runnable, runmask);
    if (id < this_context())
	__builtin_riscv_trapn(CTRAP_SCHEDULE);
}

__early void launch_thread(task_t id, thread_init_func func, void *pvt)
{
    const size_t tdata_size = __tdata_end - __tdata_start;
    struct thread_tcb *tcb = thread_tcb(id);
    uintptr_t *sp = (uintptr_t *)((char *)tcb + STACK_SIZE);

    /* Clear the whole stack, just in case */
    memset(tcb, 0, STACK_SIZE);
    if (tdata_size)
	memcpy(tcb+1, __tdata_start, tdata_size);

    tcb->stack = sp;
    tcb->mepc  = (uintptr_t)__init_thread;

    sp[-2] = (uintptr_t)func;
    sp[-1] = (uintptr_t)pvt;

    unblock_thread(id);
}
