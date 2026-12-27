#include <riscv.h>
#undef noreturn
#include "test.h"
#undef CTX_DEBUG
#include "common.h"
#include "sys.h"
#include "thread.h"
#include "semaphore.h"
#include "notifier.h"

static notifier_t events;
static sem_t park;
static volatile unsigned int stage, received;
static notifier_t work;
static notifier_t *pending;
static volatile unsigned int pending_count;
static volatile unsigned int noise_count;

static IRQHANDLER_DEF(failed) { stop(TEST_FAIL); }
IRQHANDLER_DECL(ctrap,0);
IRQHANDLER_DECL(ctrap,1);
IRQHANDLER_DECL(ctrap,2);
IRQHANDLER_DECL(ctrap,3);
IRQHANDLER_DECL(ctrap,4);
irqhandler_t handlers[96] = { [0 ... 95] = failed };
asm(".globl __trap_handler_table\n"
    ".set __trap_handler_table, handlers + 128");

static IRQHANDLER_DEF(noise)
{
    noise_count++;
    *(volatile uint32_t *)(-1024 + 5 * 4) = (1U << 16) | 97;
}

__early __preserve_none unsigned int early_init(void)
{
    memset(__dram_bss_start, 0, __dram_bss_end - __dram_bss_start);
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_SCHEDULE] = irqhandler_ctrap_0;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_YIELD] = irqhandler_ctrap_1;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_SEM] = irqhandler_ctrap_2;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_RMUTEX] = irqhandler_ctrap_3;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_NOTIFIER] = irqhandler_ctrap_4;
    return MAIN_THREAD;
}

static __preserve_none void waiter(void *arg __unused)
{
    stage = 1;
    received = notifier_wait(&events, 1, 1);
    if (current_tcb()->blocker_type != _BLOCK_UNBLOCKED)
	stop(TEST_FAIL);
    stage = 2;
    if (notifier_wait(&events, 4, 4) != 6)
	stop(TEST_FAIL);
    stage = 3;
    sem_down(&park);
    stop(TEST_FAIL);
}

static __preserve_none void completion_worker(void *arg __unused)
{
    for (;;) {
	notifier_wait(&work, 1, 1);
	notifier_t *done[8];
	unsigned int count = pending_count;
	for (unsigned int i = 0; i < count; i++)
	    done[i] = &pending[i];
	for (unsigned int i = 0; i < count; i++)
	    notifier_send(done[i], 1);
    }
}

__early __preserve_none void init(void)
{
    launch_thread(MAIN_THREAD - 1, waiter, NULL);
    if (stage != 1 || events.need != 1 ||
	events.waiters != (1U << (MAIN_THREAD - 1)) ||
	thread_tcb(MAIN_THREAD - 1)->blocker_type != _BLOCK_NOTIFIER)
	stop(TEST_FAIL);
    notifier_send(&events, 2);
    notifier_send(&events, 2);
    if (stage != 1 || events.events != 2 || events.need != 1)
	stop(TEST_FAIL);
    notifier_send(&events, 1);
    if (stage != 2 || received != 3 || events.events != 2 || events.need != 4)
	stop(TEST_FAIL);
    notifier_send(&events, 4);
    if (stage != 3 || events.events != 2 || events.waiters || events.need ||
	park.count != (1U << (MAIN_THREAD - 1)) ||
	thread_tcb(MAIN_THREAD - 1)->blocker_type != _BLOCK_SEMAPHORE)
	stop(TEST_FAIL);
    notifier_send(&events, 4);
    if (notifier_wait(&events, 6, 6) != 6 || events.events)
	stop(TEST_FAIL);
    launch_thread(ESP_THREAD, completion_worker, NULL);
    handlers[32 - 5] = noise;
    *(volatile uint32_t *)-1024 = 1U << 5;
    csrw(mie, 1U << 5);
    *(volatile uint32_t *)(-1024 + 5 * 4) = (1U << 16) | 97;
    notifier_t completions[8];
    pending = completions;
    for (unsigned int iteration = 0; iteration < 32; iteration++) {
	pending_count = 1 + (iteration & 7);
	for (unsigned int i = 0; i < pending_count; i++)
	    completions[i] = NOTIFIER_INIT;
	notifier_send(&work, 1);
	for (unsigned int i = 0; i < pending_count; i++)
	    if (notifier_wait(&completions[i], 1, 1) != 1)
		stop(TEST_FAIL);
    }
    csrw(mie, 0);
    if (!noise_count)
	stop(TEST_FAIL);
    stop(TEST_PASS);
}

__preserve_none int _main(void) { stop(TEST_FAIL); }
__early void exit(int status __unused) { stop(TEST_FAIL); }
__early void __debug(void) { stop(TEST_FAIL); }
