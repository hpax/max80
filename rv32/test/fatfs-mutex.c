#include <riscv.h>
#undef noreturn
#include "test.h"
#undef CTX_DEBUG
#include "common.h"
#include "fatfs.h"
#include "notifier.h"
#include "semaphore.h"
#include "timer.h"

static struct timer_data *pending[MAX_THREAD + 1];
static notifier_t work;
static volatile unsigned int stage, acquired;

static void fail(unsigned int line)
{
    *(volatile char *)-1 = '0' + line / 100;
    *(volatile char *)-1 = '0' + line / 10 % 10;
    *(volatile char *)-1 = '0' + line % 10;
    stop(TEST_FAIL);
}

#define FAIL() fail(__LINE__)
static IRQHANDLER_DEF(failed) { FAIL(); }
IRQHANDLER_DECL(ctrap,0);
IRQHANDLER_DECL(ctrap,1);
IRQHANDLER_DECL(ctrap,2);
IRQHANDLER_DECL(ctrap,3);
IRQHANDLER_DECL(ctrap,4);
irqhandler_t __trap_handler_table[64] = { [0 ... 63] = failed };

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

void add_timer(struct timer_data *timer)
{
    if (pending[this_thread()] || !timer->what)
	FAIL();
    pending[this_thread()] = timer;
}

void delete_timer(struct timer_data *timer)
{
    if (pending[this_thread()] != timer)
	FAIL();
    pending[this_thread()] = NULL;
}

FRESULT f_mount(FATFS *fs __unused, const TCHAR *path __unused,
		BYTE opt __unused)
{
    if (!ff_mutex_take(0))
	FAIL();
    ff_mutex_give(0);
    return FR_OK;
}

static __preserve_none void waiter(void *arg __unused)
{
    for (;;) {
	stage = 1;
	acquired = ff_mutex_take(0);
	if (acquired)
	    ff_mutex_give(0);
	stage = 2;
	notifier_wait(&work, 1, 1);
    }
}

__early __preserve_none void init(void)
{
    unsigned int thread = MAIN_THREAD - 1;
    if (!ff_mutex_create(0) || !ff_mutex_create(FF_VOLUMES) ||
	!ff_mutex_take(0) || !ff_mutex_take(0))
	FAIL();
    launch_thread(thread, waiter, NULL);
    if (stage != 1 || !pending[thread] ||
	thread_tcb(thread)->blocker_type != _BLOCK_NOTIFIER)
	FAIL();
    ff_mutex_give(0);
    if (stage != 1)
	FAIL();
    ff_mutex_give(0);
    if (stage != 2 || !acquired || pending[thread])
	FAIL();

    if (!ff_mutex_take(0))
	FAIL();
    notifier_send(&work, 1);
    if (stage != 1 || !pending[thread])
	FAIL();
    pending[thread]->what(pending[thread]);
    if (stage != 2 || acquired || pending[thread])
	FAIL();
    ff_mutex_give(0);
    if (fatfs_mount(NULL, "", 0) != FR_OK ||
	!ff_mutex_take(0) || !ff_mutex_take(FF_VOLUMES))
	FAIL();
    ff_mutex_give(FF_VOLUMES);
    ff_mutex_give(0);
    stop(TEST_PASS);
}

__preserve_none int _main(void) { stop(TEST_FAIL); }
__early void exit(int status __unused) { stop(TEST_FAIL); }
__early void __debug(void) { stop(TEST_FAIL); }
