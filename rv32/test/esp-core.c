/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <riscv.h>
#undef noreturn
#include "test.h"
#undef CTX_DEBUG
#include "common.h"
#include "io.h"
#include "console.h"
#include "esp.h"
#include "boardinfo_fpga.h"
#include "config.h"
#include "semaphore.h"
#include "rmutex.h"

static uint32_t remote_irq, remote_ack, remote_flags, remote_set;
static uint16_t clock_tick;
static uint32_t clock_date;

static uint32_t *irq_status(void)
{
    remote_irq &= ~remote_ack;
    remote_ack = 0;
    return &remote_irq;
}
static uint32_t *spi_status(void)
{
    remote_flags |= remote_set;
    remote_set = 0;
    return &remote_flags;
}

#undef ESP_CPU_IRQ
#undef ESP_CPU_IRQ_CLR
#undef ESP_SPI_IRQ
#undef ESP_SPI_IRQ_SET
#undef SYSCLOCK_TICK_HOLD
#undef SYSCLOCK_DATETIME
#undef SYS_BOARDCFG
#define ESP_CPU_IRQ (*irq_status())
#define ESP_CPU_IRQ_CLR remote_ack
#define ESP_SPI_IRQ (*spi_status())
#define ESP_SPI_IRQ_SET remote_set
#define SYSCLOCK_TICK_HOLD clock_tick
#define SYSCLOCK_DATETIME clock_date
#define SYS_BOARDCFG 0

#include "../esp.c"

char config_buf[CONFIG_BUFSIZE];
union board_info_block board_info_raw;
volatile bool do_update_config;
static uint32_t maintenance_pending;
__preserve_most void maintenance_request(uint32_t events)
{
    maintenance_pending |= events;
}
void con_printf(const char *fmt __unused, ...) {}
void con_puts(const char *str __unused) {}

static sem_t peer_event;
static volatile unsigned int peer_started;

static IRQHANDLER_DEF(failed) { stop(TEST_FAIL); }
IRQHANDLER_DECL(ctrap,0);
IRQHANDLER_DECL(ctrap,1);
IRQHANDLER_DECL(ctrap,2);
IRQHANDLER_DECL(ctrap,3);
IRQHANDLER_DECL(ctrap,4);
irqhandler_t __trap_handler_table[64] = { [0 ... 63] = failed };

__early __preserve_none unsigned int early_init(void)
{
    memset(__dram_bss_start, 0, __dram_bss_end - __dram_bss_start);
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_YIELD] = irqhandler_ctrap_1;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_SEM] = irqhandler_ctrap_2;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_RMUTEX] = irqhandler_ctrap_3;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_SCHEDULE] = irqhandler_ctrap_0;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_NOTIFIER] = irqhandler_ctrap_4;
    return ABC_THREAD;
}

static __preserve_none void peer(void *arg __unused)
{
    peer_started = 1;
    if (esplink_head.magic != ESPLINK_HEAD_MAGIC ||
	!(ESP_SPI_IRQ & (1 << EL_UIRQ_READY)))
	stop(TEST_FAIL);
    remote_irq = (1 << EL_DIRQ_HELLO) | (1 << EL_DIRQ_CONFIG);
    irqhandler_esp_0(ESP_IRQ, this_context());
    sem_down(&peer_event);
    if (!(ESP_SPI_IRQ & (1 << EL_UIRQ_OTA)))
	stop(TEST_FAIL);
    remote_flags &= ~(1 << EL_UIRQ_OTA);
    remote_irq |= 1 << EL_DIRQ_DONE;
    irqhandler_esp_0(ESP_IRQ, this_context());
}

static void check_coalesced_work(void)
{
    struct esp_request requests[10] = {0};

    rmutex_get(&esp_mutex);
    if (esp_requests)
	stop(TEST_FAIL);
    for (size_t i = 0; i < ARRAY_SIZE(requests); i++) {
	requests[i].type = ESP_PUTC;
	requests[i].ring = 0;
	requests[i].len = i;
	requests[i].result = -1;
	*esp_request_tail = &requests[i];
	esp_request_tail = &requests[i].next;
    }
    rmutex_put(&esp_mutex);
    tsync.set.tick = 12345;
    tsync.set.td = 0x456789ab;
    tsync.set.update = 1;
    remote_irq |= (1 << EL_DIRQ_BOARDINFO) | (1 << EL_DIRQ_TIME);
    irqhandler_esp_0(ESP_IRQ, this_context());
    notifier_send(&esp_event, ESP_EVENT_REQUEST);
    notifier_send(&esp_event, ESP_EVENT_REQUEST);

    for (size_t i = 0; i < ARRAY_SIZE(requests); i++) {
	notifier_wait(&requests[i].done, ESP_DONE, ESP_DONE);
	if (requests[i].result != (intptr_t)(RINGBUF_BUF_SIZE - 2 - i) ||
	    rb_buf[0][1][i + 1] != i)
	    stop(TEST_FAIL);
    }
    if (maintenance_pending != (MAINTENANCE_BOARDINFO | MAINTENANCE_RTC) ||
	clock_tick != 12345 || clock_date != 0x456789ab || esp_requests ||
	rb_dstr[0].head != ARRAY_SIZE(requests) + 1 || ESP_CPU_IRQ)
	stop(TEST_FAIL);
}

static void check_netdev(void)
{
    esp_netdev_request(3);
    if (netdev.request != 3)
	stop(TEST_FAIL);
    rb_dstr[EL_RB_NETDEV].head = 7;
    rb_dstr[EL_RB_NETDEV].tail = 3;
    rb_ustr[EL_RB_NETDEV].head = 5;
    rb_ustr[EL_RB_NETDEV].tail = 4;
    netdev.generation = 1;
    struct esplink_netdev state = esp_netdev_state();
    if (state.generation != 1 || state.connected || netdev.ack != 1 ||
	rb_dstr[EL_RB_NETDEV].head != 4 || rb_dstr[EL_RB_NETDEV].tail != 5)
	stop(TEST_FAIL);
    netdev.connecting = 1;
    state = esp_netdev_state();
    if (!state.connecting || state.connected)
	stop(TEST_FAIL);
    char data[8] = {0};
    if (esp_rb_write_some(EL_RB_NETDEV, "abc", 3))
	stop(TEST_FAIL);
    netdev.connected = 1;
    netdev.connecting = 0;
    memcpy(rb_buf[EL_RB_NETDEV][0] + 5, "abc", 3);
    rb_ustr[EL_RB_NETDEV].head = 8;
    if (esp_rb_read_some(EL_RB_NETDEV, data, sizeof data) != 3 ||
	data[0] != 'a' || data[1] != 'b' || data[2] != 'c' ||
	rb_dstr[EL_RB_NETDEV].tail != 8)
	stop(TEST_FAIL);
    rb_dstr[EL_RB_NETDEV].head = RINGBUF_BUF_SIZE + 2;
    if (esp_rb_write_some(EL_RB_NETDEV, "xyz", 3) != 2 ||
	rb_dstr[EL_RB_NETDEV].head != RINGBUF_BUF_SIZE + 4 ||
	rb_buf[EL_RB_NETDEV][1][2] != 'x' || rb_buf[EL_RB_NETDEV][1][3] != 'y' ||
	esp_rb_write_some(EL_RB_NETDEV, "z", 1))
	stop(TEST_FAIL);
    netdev.generation = 2;
    if (esp_rb_read_some(EL_RB_NETDEV, data, sizeof data) ||
	esp_rb_write_some(EL_RB_NETDEV, data, sizeof data))
	stop(TEST_FAIL);
    state = esp_netdev_state();
    if (state.generation != 2 || netdev.ack != 2 ||
	rb_dstr[EL_RB_NETDEV].head != rb_ustr[EL_RB_NETDEV].tail)
	stop(TEST_FAIL);
    netdev.connecting = 1;
    esp_connected = false;
    state = esp_netdev_state();
    if (state.connected || state.connecting || state.active != state.request ||
	!netdev.connecting)
	stop(TEST_FAIL);
    esp_connected = true;
    netdev.connecting = 0;
}

__early __preserve_none void init(void)
{
    launch_thread(ESP_THREAD + 1, peer, NULL);
    if (peer_started)
	stop(TEST_FAIL);
    esp_init();
    if (!peer_started || !esp_connected || !do_update_config)
	stop(TEST_FAIL);
    if (esp_rb_putc(0, 'x') != RINGBUF_BUF_SIZE - 1 ||
	esp_rb_status(0) != (RB_CONNECTED | RB_TXFREE))
	stop(TEST_FAIL);
    char data[8];
    if (rb_buf[0][1][0] != 'x' || rb_dstr[0].head != 1)
	stop(TEST_FAIL);
    memcpy(rb_buf[0][0] + RINGBUF_BUF_SIZE - 2, "ab", 2);
    memcpy(rb_buf[0][0], "cd", 2);
    rb_dstr[0].tail = UINT32_MAX - 1;
    rb_ustr[0].head = 2;
    if (esp_rb_read(0, data, 4) != 4 ||
	data[0] != 'a' || data[1] != 'b' || data[2] != 'c' || data[3] != 'd' ||
	rb_dstr[0].tail != 2 || esp_rb_getc(0) != -1)
	stop(TEST_FAIL);
    if (esp_rb_getc(EL_RB_COUNT) != -1 ||
	esp_rb_write(EL_RB_COUNT, data, 1) != 0)
	stop(TEST_FAIL);
    check_coalesced_work();
    check_netdev();
    sem_up(&peer_event);
    esp_ota(data, sizeof data);
    if (ota.data || ota.len || this_context() != ABC_THREAD)
	stop(TEST_FAIL);
    stop(TEST_PASS);
}

__preserve_none int _main(void) { stop(TEST_FAIL); }
__early void exit(int status __unused) { stop(TEST_FAIL); }
__early void __debug(void) { stop(TEST_FAIL); }
