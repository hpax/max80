#include <riscv.h>
#undef noreturn
#include "test.h"
#undef CTX_DEBUG
#include "common.h"
#include "io.h"
#include "thread.h"
#include "semaphore.h"
#include "../services.c"

static no_return service_failure(unsigned int line)
{
    *(volatile uint32_t *)-16 = line;
    *(volatile uint32_t *)-16 = csrr(mcause);
    stop(TEST_FAIL);
}

static IRQHANDLER_DEF(failed) { service_failure(__LINE__); }
IRQHANDLER_DECL(ctrap,0);
IRQHANDLER_DECL(ctrap,1);
IRQHANDLER_DECL(ctrap,2);
IRQHANDLER_DECL(ctrap,4);
irqhandler_t __trap_handler_table[64] = { [0 ... 63] = failed };

static sem_t observed, disk_release, rtc_release;
static unsigned int polls, configurations, shutdowns, rtc_writes, board_writes;
static unsigned int rpc_requests, rpc_stops;
static bool hold_disk, hold_rtc, shutdown_in_poll;
static _Thread_local volatile uint32_t tls_marker = 0x12345678;

void rpc_start(void) {}

__early __preserve_none unsigned int early_init(void)
{
    memset(__dram_bss_start, 0, __dram_bss_end - __dram_bss_start);
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_SCHEDULE] = irqhandler_ctrap_0;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_YIELD] = irqhandler_ctrap_1;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_SEM] = irqhandler_ctrap_2;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_NOTIFIER] = irqhandler_ctrap_4;
    return ABC_THREAD;
}

static __noinline void check_worker(unsigned int id, size_t size)
{
    volatile char frame[2048];
    uintptr_t sp;
    asm volatile("mv %0, sp" : "=r"(sp));
    if (this_context() != id || current_tcb() != thread_tcb(id) ||
	(uintptr_t)thread_tcb(id) < SDRAM_ADDR ||
	(size_t)((char *)___thread_stacks[id].top -
		 (char *)thread_tcb(id)) != size ||
	sp <= (uintptr_t)thread_tp(id) ||
	tls_marker != 0x12345678)
	service_failure(__LINE__);
    frame[0] = 1;
    frame[sizeof frame - 1] = 2;
    asm volatile("" : "+m"(frame));
}

void rpc_process(void)
{
    check_worker(MAINTENANCE_THREAD, 4096);
    rpc_requests++;
    sem_up(&observed);
}

void rpc_shutdown(void)
{
    if (this_context() != FILESYSTEM_THREAD)
	service_failure(__LINE__);
    rpc_stops++;
}

void abcdisk_config(void)
{
    check_worker(FILESYSTEM_THREAD, 8192);
    configurations++;
}

void abcdisk_io_poll(void)
{
    bool do_shutdown = shutdown_in_poll;
    shutdown_in_poll = false;
    check_worker(FILESYSTEM_THREAD, 8192);
    polls++;
    sem_up(&observed);
    if (hold_disk)
	sem_down(&disk_release);
    if (do_shutdown)
	filesystem_shutdown();
}

void abcdisk_shutdown(void)
{
    check_worker(FILESYSTEM_THREAD, 8192);
    shutdowns++;
}

void write_rtc(void)
{
    check_worker(MAINTENANCE_THREAD, 4096);
    rtc_writes++;
    sem_up(&observed);
    if (hold_rtc)
	sem_down(&rtc_release);
}

void rom_update_boardinfo(void)
{
    check_worker(MAINTENANCE_THREAD, 4096);
    board_writes++;
    sem_up(&observed);
}

static void wait_observed(unsigned int count)
{
    while (count--)
	sem_down(&observed);
    if (this_context() != ABC_THREAD)
	service_failure(__LINE__);
}

__early __preserve_none void init(void)
{
    filesystem_request(FILESYSTEM_CONFIG);
    filesystem_request(FILESYSTEM_CONFIG);
    maintenance_request(MAINTENANCE_BOARDINFO);
    maintenance_request(MAINTENANCE_BOARDINFO);
    hold_disk = true;
    services_init();
    wait_observed(1);
    if (polls != 1 || configurations != 1 || board_writes)
	service_failure(__LINE__);

    /* A blocked disk operation must not hold up the ABC or maintenance task. */
    wait_observed(1);
    if (board_writes != 1)
	service_failure(__LINE__);

    hold_rtc = true;
    maintenance_request(MAINTENANCE_RTC);
    wait_observed(1);
    maintenance_request(MAINTENANCE_RTC | MAINTENANCE_BOARDINFO | MAINTENANCE_RPC);
    maintenance_request(MAINTENANCE_RTC | MAINTENANCE_BOARDINFO | MAINTENANCE_RPC);
    hold_rtc = false;
    sem_up(&rtc_release);
    wait_observed(3);
    if (rtc_writes != 2 || board_writes != 2 || rpc_requests != 1)
	service_failure(__LINE__);

    /* Requests arriving during I/O are retained and coalesced. */
    filesystem_request(FILESYSTEM_CONFIG | FILESYSTEM_POLL);
    filesystem_request(FILESYSTEM_CONFIG | FILESYSTEM_POLL);
    hold_disk = false;
    sem_up(&disk_release);
    wait_observed(1);
    if (configurations != 2 || polls != 2)
	service_failure(__LINE__);

    maintenance_request(MAINTENANCE_BOARDINFO);
    wait_observed(1);
    if (!(filesystem_events.waiters & (1U << FILESYSTEM_THREAD)) ||
	(___runnable & (1U << FILESYSTEM_THREAD)) ||
	polls != 2 || board_writes != 3)
	service_failure(__LINE__);

    shutdown_in_poll = true;
    filesystem_request(FILESYSTEM_POLL);
    wait_observed(1);
    filesystem_shutdown();
    if (shutdowns != 1 || rpc_stops != 1)
	service_failure(__LINE__);
    filesystem_request(FILESYSTEM_POLL | FILESYSTEM_CONFIG);
    filesystem_shutdown();
    if (shutdowns != 1 || polls != 3 || configurations != 2)
	service_failure(__LINE__);
    stop(TEST_PASS);
}

__preserve_none int _main(void) { service_failure(__LINE__); }
__early void exit(int status __unused) { service_failure(__LINE__); }
__early void __debug(void) { service_failure(__LINE__); }
