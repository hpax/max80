/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <riscv.h>
#undef noreturn
#include "test.h"
#undef CTX_DEBUG
#include "common.h"
#include "sys.h"
#include "thread.h"
#include "console.h"
#include "semaphore.h"
#include <string.h>

static IRQHANDLER_DEF(failed) { stop(TEST_FAIL); }
irqhandler_t __trap_handler_table[64] = { [0 ... 63] = failed };
IRQHANDLER_DECL(ctrap,0);
IRQHANDLER_DECL(ctrap,2);
static sem_t park;
static volatile bool worker_started;
static _Thread_local volatile uint32_t tls_marker = 0x12345678;

__early __preserve_none unsigned int early_init(void)
{
    memset(__dram_bss_start, 0, __dram_bss_end - __dram_bss_start);
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_SCHEDULE] = irqhandler_ctrap_0;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_SEM] = irqhandler_ctrap_2;
    return MAIN_THREAD;
}

static __noinline void print_from_poll(void)
{
    /* The real disk poll reserves 240 bytes before calling the formatter. */
    volatile char frame[240];
    frame[0] = 0;
    frame[239] = 1;
    asm volatile("" : "+m"(frame));
    con_printf("sdcard: reading %d sectors at %u to %p\n",
               32, 0U, (void *)0x02000000);
    asm volatile("" : "+m"(frame));
}

static __preserve_none void worker(void *arg __unused)
{
    struct thread_tcb *tp;
    uintptr_t sp;
    asm("mv %0, tp" : "=r"(tp));
    asm("mv %0, sp" : "=r"(sp));
    if (this_context() != 2 || tp != thread_tp(2) ||
        current_tcb() != thread_tcb(2) ||
        sp <= (uintptr_t)thread_tp(2) ||
        sp > (uintptr_t)___thread_stacks[2].top ||
        tls_marker != 0x12345678)
        stop(TEST_FAIL);
    worker_started = true;
    sem_down(&park);
    stop(TEST_FAIL);
}

__early __preserve_none void init(void)
{
    struct thread_tcb before = *thread_tcb(MAIN_THREAD);
    print_from_poll();
    if (memcmp(&before, thread_tcb(MAIN_THREAD), sizeof before))
        stop(TEST_FAIL);
    launch_thread(2, worker, NULL);
    if (!worker_started || this_context() != MAIN_THREAD ||
        current_tcb() != thread_tcb(MAIN_THREAD) ||
        thread_tcb(MAIN_THREAD)->stack != before.stack ||
        thread_tcb(MAIN_THREAD)->resume ||
        thread_tcb(MAIN_THREAD)->blocker_type)
        stop(TEST_FAIL);
    stop(TEST_PASS);
}

__preserve_none int _main(void) { stop(TEST_FAIL); }
__early void exit(int status __unused) { stop(TEST_FAIL); }
__early void __debug(void) { stop(TEST_FAIL); }
void *_sbrk(ptrdiff_t increment __unused) { stop(TEST_FAIL); }
