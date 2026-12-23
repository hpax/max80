/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <riscv.h>
#undef noreturn
#include "test.h"
#undef CTX_DEBUG
#include "common.h"
#include "sys.h"
#include "thread.h"
#include "semaphore.h"
#include "services.h"

notifier_t abc_notifier;

static void wait_main_event(void)
{
    if (notifier_wait(&abc_notifier, -1, -1) != ABCEVENT_ESP)
	stop(TEST_FAIL);
}

static volatile unsigned int stage;
static sem_t park;

static IRQHANDLER_DEF(failed)
{
    stop(TEST_FAIL);
}

static IRQHANDLER_DEF(signal_irq)
{
    if (this_context() != CTX_MACHINE)
	stop(TEST_FAIL);
    stage++;
    abc_request(ABCEVENT_ESP);
}

IRQHANDLER_DECL(ctrap,0);
IRQHANDLER_DECL(ctrap,1);
IRQHANDLER_DECL(ctrap,2);
IRQHANDLER_DECL(ctrap,3);
IRQHANDLER_DECL(ctrap,4);
irqhandler_t handlers[96] = {
    [0 ... 95] = failed
};
asm(".globl __trap_handler_table\n"
    ".set __trap_handler_table, handlers + 128");

__early __preserve_none unsigned int early_init(void)
{
    memset(__dram_bss_start, 0, __dram_bss_end - __dram_bss_start);
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_YIELD] = irqhandler_ctrap_1;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_SEM] = irqhandler_ctrap_2;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_RMUTEX] = irqhandler_ctrap_3;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_SCHEDULE] = irqhandler_ctrap_0;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_NOTIFIER] = irqhandler_ctrap_4;
    __trap_handler_table[-ESP_IRQ] = signal_irq;
    return ABC_THREAD;
}

static __preserve_none void esp_worker(void *arg __unused)
{
    if (this_context() != ESP_THREAD || stage)
	stop(TEST_FAIL);
    stage = 1;
    abc_request(ABCEVENT_ESP);
    if (stage != 2)
	stop(TEST_FAIL);
    stage = 3;
    abc_request(ABCEVENT_ESP);
    sem_down(&park);
    stop(TEST_FAIL);
}

__early __preserve_none void init(void)
{
    _Static_assert(ESP_THREAD > ABC_THREAD, "ESP must not preempt ABC");
    launch_thread(ESP_THREAD, esp_worker, NULL);
    if (stage)
	stop(TEST_FAIL);
    /* Repeated notifications coalesce and do not leave a busy main thread. */
    abc_request(ABCEVENT_ESP);
    abc_request(ABCEVENT_ESP);
    wait_main_event();
    if (stage)
	stop(TEST_FAIL);
    wait_main_event();
    if (stage != 1 || this_context() != ABC_THREAD)
	stop(TEST_FAIL);
    stage = 2;
    wait_main_event();
    if (stage != 3)
	stop(TEST_FAIL);
    /* An IRQ received by the idle dispatcher must wake the ABC thread too. */
    *(volatile uint32_t *)(intptr_t)-1024 = 1U << ESP_IRQ;
    unmask_irq(ESP_IRQ);
    *(volatile uint32_t *)(intptr_t)(-1024 + ESP_IRQ * 4) =
	(600U << 16) | 500;
    wait_main_event();
    if (stage != 4)
	stop(TEST_FAIL);
    /* The next idle wakeup resumes the same context, not another thread. */
    *(volatile uint32_t *)(intptr_t)(-1024 + ESP_IRQ * 4) =
	(600U << 16) | 500;
    wait_main_event();
    if (stage != 5)
	stop(TEST_FAIL);
    stop(TEST_PASS);
}

__preserve_none int _main(void) { stop(TEST_FAIL); }
__early void exit(int status __unused) { stop(TEST_FAIL); }
__early void __debug(void) { stop(TEST_FAIL); }
