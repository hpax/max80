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

#define TCM_STACK_BYTES (STACK_SIZE * 2 + MAIN_STACK_SIZE)
static char tcm_stacks[TCM_STACK_BYTES]
    ___section(".stack","aw",@nobits) __aligned(16);
static char dram_stacks[STACK_SIZE * 3 + FILESYSTEM_STACK_SIZE +
			MAINTENANCE_STACK_SIZE] __dram_bss __aligned(16);

#define STACK_REGION(base, offset, size) \
    { (struct thread_tcb *)((base) + (offset)), \
      (uintptr_t *)((base) + (offset) + (size)) }
const struct thread_stack ___thread_stacks[MAX_THREAD + 1] __rodata_hot = {
    [CTX_MACHINE] = STACK_REGION(tcm_stacks, 0, STACK_SIZE),
    [CTX_DEBUG] = STACK_REGION(dram_stacks, 0, STACK_SIZE),
    [2] = STACK_REGION(dram_stacks, STACK_SIZE, STACK_SIZE),
    [3] = STACK_REGION(dram_stacks, STACK_SIZE * 2, STACK_SIZE),
    [MAIN_THREAD] = STACK_REGION(tcm_stacks, STACK_SIZE, MAIN_STACK_SIZE),
    [ESP_THREAD] = STACK_REGION(tcm_stacks, STACK_SIZE + MAIN_STACK_SIZE,
			       STACK_SIZE),
    [FILESYSTEM_THREAD] = STACK_REGION(dram_stacks, STACK_SIZE * 3,
				      FILESYSTEM_STACK_SIZE),
    [MAINTENANCE_THREAD] = STACK_REGION(dram_stacks,
				       STACK_SIZE * 3 + FILESYSTEM_STACK_SIZE,
				       MAINTENANCE_STACK_SIZE)
};
#undef STACK_REGION

extern noreturn void __init_thread(void);
_Thread_local int errno;
__sbss int32_t ___runnable;
__sbss sem_t ___main_event;
__sbss int32_t ___main_pending;

__hot __text_hot __preserve_most void irq_wake_main(void)
{
    int32_t pending = _lr_w(&___main_pending);
    _sc_w(&___main_pending, 1);
    if (!pending)
	sem_up(&___main_event);
}

void wait_main_event(void)
{
    sem_down(&___main_event);
    _lr_w(&___main_pending);
    _sc_w(&___main_pending, 0);
}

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
}
