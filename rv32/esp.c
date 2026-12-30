#include "compiler.h"
#include "common.h"
#include "io.h"
#include "console.h"
#include "esp.h"
#include "boardinfo_fpga.h"
#include "config.h"
#include <notifier.h>
#include <rmutex.h>
#include <thread.h>
#include "services.h"
#include "rpc.h"

struct esplink_head __esplink_head esplink_head;
static volatile __esplink struct esplink_timesync tsync;
static volatile __esplink struct esplink_ota ota;
static volatile __esplink struct esplink_netdev netdev;

volatile __esplink char board_info_esp[BOARDINFO_SIZE];

enum esp_event {
    ESP_EVENT_IRQ = 1,
    ESP_EVENT_REQUEST = 2,
    ESP_EVENT_ALL = ESP_EVENT_IRQ | ESP_EVENT_REQUEST,
    ESP_DONE = 1
};

static notifier_t config_done, esp_event, ota_done;
static rmutex_t esp_mutex, ota_mutex;
static bool esp_connected, rb_changed;

IRQHANDLER(esp,0)
{
    mask_irq(ESP_IRQ);
    notifier_send(&esp_event, ESP_EVENT_IRQ);
}

static void esp_process_irq(void)
{
    uint32_t irqstatus = ESP_CPU_IRQ;
    ESP_CPU_IRQ_CLR = irqstatus;

    if (irqstatus & (1 << EL_DIRQ_UNDERRUN)) {
	con_printf("esp: ESP link memory underrun!!\n");
	ESP_SPI_IRQ = (1 << EL_UIRQ_READY); /* Block writes, reinitialize! */
	esp_connected = false;
	return;
    }
    if (irqstatus & (1 << EL_DIRQ_TIME)) {
	__riscv_fence();
	if (tsync.set.update) {
	    SYSCLOCK_TICK_HOLD = tsync.set.tick;
	    SYSCLOCK_DATETIME  = tsync.set.td;
	    tsync.set.update = 0;
	    maintenance_request(MAINTENANCE_RTC);
	} else {
	    tsync.get.td   = SYSCLOCK_DATETIME;
	    tsync.get.tick = SYSCLOCK_TICK_HOLD;
	    __riscv_fence();
	    ESP_SPI_IRQ_SET = 1 << EL_UIRQ_TIME;
	}
    }
    if (irqstatus & (1 << EL_DIRQ_BOARDINFO))
	maintenance_request(MAINTENANCE_BOARDINFO);
    if (irqstatus & (1 << EL_DIRQ_RPC))
	maintenance_request(MAINTENANCE_RPC);

    if (irqstatus & (1 << EL_DIRQ_HELLO)) {
	con_puts("esp: Got hello, sending ready...\n");
	/* Hello, are you there? Yes, I'm here, and you can write data now */
	ESP_SPI_IRQ_SET = (1 << EL_UIRQ_READY)|(1 << EL_UIRQ_WREN);
	esp_connected = true;
    }

    if (irqstatus & (1 << EL_DIRQ_CONFIG)) {
	con_puts("esp: Got configuration\n");
	do_update_config = true;
	notifier_send(&config_done, ESP_DONE);
    }

    /*
     * Check to see if we got hello after an OTA process was completed
     * or aborted; ESP will send EL_DIRQ_DONE to wake us up.
     */
    rmutex_get(&esp_mutex);
    bool completed = ota.data && !(ESP_SPI_IRQ & (1 << EL_UIRQ_OTA));
    if (completed) {
	ota.data = NULL;
	ota.len  = 0;
	__riscv_fence();
    }
    rmutex_put(&esp_mutex);
    if (completed)
	notifier_send(&ota_done, ESP_DONE);
    if (irqstatus)
	abc_request(ABCEVENT_ESP);
}

void esp_ota(const void *data, size_t len)
{
    rmutex_get(&ota_mutex);
    rmutex_get(&esp_mutex);

    ota.data = data;
    ota.len  = len;
    __riscv_fence();

    ESP_SPI_IRQ_SET = 1 << EL_UIRQ_OTA;
    rmutex_put(&esp_mutex);
    if (data)
	notifier_wait(&ota_done, ESP_DONE, ESP_DONE);
    rmutex_put(&ota_mutex);
}

#define RINGBUF_BUF_SIZE 4096	/* Must be a power of 2 */

static __esplink uint8_t rb_buf[EL_RB_COUNT][2][RINGBUF_BUF_SIZE];

static __esplink struct esplink_ringbuf_desc       rb_desc[EL_RB_COUNT];
static volatile __esplink struct esplink_ptrs_dstr rb_dstr[EL_RB_COUNT];
static volatile __esplink struct esplink_ptrs_ustr rb_ustr[EL_RB_COUNT];

static void esplink_rb_init(void)
{
    unsigned int i;

    memset((void *)rb_dstr, 0, sizeof rb_dstr);
    memset((void *)rb_ustr, 0, sizeof rb_ustr);
    for (i = 0; i < EL_RB_COUNT; i++) {
	rb_desc[i].dstr.start = rb_buf[i][0];
	rb_desc[i].dstr.size  = RINGBUF_BUF_SIZE;
	rb_desc[i].ustr.start = rb_buf[i][1];
	rb_desc[i].ustr.size  = RINGBUF_BUF_SIZE;
    }

    esplink_head.rb.desc       = rb_desc;
    esplink_head.rb.dstr       = (void *)rb_dstr;
    esplink_head.rb.ustr       = (void *)rb_ustr;
    esplink_head.rb.count      = EL_RB_COUNT;
}

/*
 * Read and write from ring buffers. These are atomic only; on failure
 * returns the amount of data/space available, but does NOT advance
 * any pointers nor copy any data.
 */
static size_t esp_rb_read_direct(enum esplink_ringbuf_user ring,
				 void *data, size_t len)
{
    if (unlikely(!len))
	return 0;

    __riscv_fence();

    const size_t size          = rb_desc[ring].dstr.size;
    const size_t sizemask      = size - 1;
    const uint8_t * const base = rb_desc[ring].dstr.start;
    size_t head                = rb_ustr[ring].head;
    size_t tail                = rb_dstr[ring].tail;
    size_t avail               = (uint32_t)(head - tail);
    size_t offset              = tail & sizemask;
    uint8_t *p                 = data;
    size_t xlen                = len;

    if (avail > size)
	return 0;
    if (avail < xlen)
	return avail;

    if (offset + xlen > size) {
	size_t left = size - offset;
	memcpy(p, base + offset, left);
	p += left;
	xlen -= left;
	offset = 0;
    }
    memcpy(p, base + offset, xlen);
    __riscv_fence();
    rb_dstr[ring].tail = tail + len;
    rb_changed = true;

    return len;
}

static size_t esp_rb_write_direct(enum esplink_ringbuf_user ring,
		    const void *data, size_t len)
{
    if (unlikely(!len))
	return 0;

    __riscv_fence();

    const size_t size          = RINGBUF_BUF_SIZE;
    const size_t sizemask      = size - 1;
    uint8_t * const base       = rb_desc[ring].ustr.start;
    size_t tail                = rb_ustr[ring].tail;
    size_t head                = rb_dstr[ring].head;
    size_t used                = (uint32_t)(head - tail);
    size_t avail               = used <= size ? size - used : 0;
    size_t offset              = head & sizemask;
    const uint8_t *p           = data;
    size_t xlen                = len;

    if (avail < xlen)
	return avail;

    if (offset + xlen > size) {
	size_t left = size - offset;
	memcpy(base + offset, p, left);
	p += left;
	xlen -= left;
	offset = 0;
    }
    memcpy(base + offset, p, xlen);
    __riscv_fence();
    rb_dstr[ring].head = head + len;
    rb_changed = true;

    return len;
}

/*
 * Faster/simpler versions for reading/writing a single byte at a time;
 * esp_rb_getc() returns -1 if the ring is empty.
 *
 * esp_rb_putc() returns -1 on failure, otherwise the number of
 * bytes still free in the ring (a nonnegative number.)
 */
static int esp_rb_getc_direct(enum esplink_ringbuf_user ring)
{
    __riscv_fence();

    const size_t size          = RINGBUF_BUF_SIZE;
    const size_t sizemask      = size - 1;
    const uint8_t * const base = rb_desc[ring].dstr.start;
    size_t head                = rb_ustr[ring].head;
    size_t tail                = rb_dstr[ring].tail;
    int data;

    if (tail == head || (uint32_t)(head - tail) > size)
	return -1;		/* Buffer empty */

    data = base[tail & sizemask];
    __riscv_fence();
    tail++;
    rb_dstr[ring].tail = tail;

    rb_changed = true;

    return data;
}

static int esp_rb_putc_direct(enum esplink_ringbuf_user ring, uint8_t data)
{
    __riscv_fence();

    const size_t size          = RINGBUF_BUF_SIZE;
    const size_t sizemask      = size - 1;
    uint8_t * const base       = rb_desc[ring].ustr.start;
    size_t tail                = rb_ustr[ring].tail;
    size_t head                = rb_dstr[ring].head;
    size_t used                = (uint32_t)(head - tail);
    int avail                  = used <= size ? size - used : 0;

    if (!avail)
	return -1;

    base[head & sizemask] = data;
    __riscv_fence();
    head++;
    rb_dstr[ring].head = head;
    rb_changed = true;

    return avail - 1;
}

static enum ringbuf_status esp_rb_status_direct(enum esplink_ringbuf_user ring)
{
    __riscv_fence();

    const size_t size          = RINGBUF_BUF_SIZE;
    const size_t utail         = rb_ustr[ring].tail;
    const size_t dhead         = rb_ustr[ring].head;
    const size_t uhead         = rb_dstr[ring].head;
    const size_t dtail         = rb_dstr[ring].tail;
    enum ringbuf_status status = RB_CONNECTED;

    if ((uint32_t)(dhead - dtail) && (uint32_t)(dhead - dtail) <= size)
	status |= RB_RXDATA;
    if ((uint32_t)(uhead - utail) < size)
	status |= RB_TXFREE;

    return status;
}

enum esp_request_type {
    ESP_READ, ESP_WRITE, ESP_GETC, ESP_PUTC, ESP_STATUS,
    ESP_READ_SOME, ESP_WRITE_SOME, ESP_NETDEV_STATE, ESP_NETDEV_REQUEST
};

struct esp_request {
    struct esp_request *next;
    notifier_t done;
    enum esp_request_type type;
    enum esplink_ringbuf_user ring;
    void *data;
    size_t len;
    intptr_t result;
};

static struct esp_request *esp_requests, **esp_request_tail = &esp_requests;

static void esp_request_process(struct esp_request *req)
{
    if (req->type == ESP_NETDEV_REQUEST) {
	netdev.request = req->len;
	__riscv_fence();
	rb_changed = true;
	return;
    }
    if (req->type == ESP_NETDEV_STATE) {
	struct esplink_netdev state = netdev;
	if (!esp_connected) {
	    state.connected = 0;
	    state.connecting = 0;
	    state.active = state.request;
	}
	if (state.generation != state.ack) {
	    rb_dstr[EL_RB_NETDEV].tail = rb_ustr[EL_RB_NETDEV].head;
	    rb_dstr[EL_RB_NETDEV].head = rb_ustr[EL_RB_NETDEV].tail;
	    __riscv_fence();
	    netdev.ack = state.generation;
	    rb_changed = true;
	}
	*(struct esplink_netdev *)req->data = state;
	return;
    }
    if (!esp_connected || req->ring >= EL_RB_COUNT)
	return;
    if (req->ring == EL_RB_NETDEV &&
	(!netdev.connected || netdev.generation != netdev.ack))
	return;
    switch (req->type) {
    case ESP_READ:
	req->result = esp_rb_read_direct(req->ring, req->data, req->len);
	break;
    case ESP_WRITE:
	req->result = esp_rb_write_direct(req->ring, req->data, req->len);
	break;
    case ESP_GETC:
	req->result = esp_rb_getc_direct(req->ring);
	break;
    case ESP_PUTC:
	req->result = esp_rb_putc_direct(req->ring, req->len);
	break;
    case ESP_STATUS:
	req->result = esp_rb_status_direct(req->ring);
	break;
    case ESP_READ_SOME:
    case ESP_WRITE_SOME:
    {
	__riscv_fence();
	uint32_t used = req->type == ESP_READ_SOME ?
	    rb_ustr[req->ring].head - rb_dstr[req->ring].tail :
	    rb_dstr[req->ring].head - rb_ustr[req->ring].tail;
	size_t avail = used <= RINGBUF_BUF_SIZE ?
	    (req->type == ESP_READ_SOME ? used : RINGBUF_BUF_SIZE - used) : 0;
	size_t len = min(req->len, avail);
	req->result = req->type == ESP_READ_SOME ?
	    esp_rb_read_direct(req->ring, req->data, len) :
	    esp_rb_write_direct(req->ring, req->data, len);
	break;
    }
    case ESP_NETDEV_STATE:
    case ESP_NETDEV_REQUEST:
	break;
    }
}

static void esp_ring_notify(void)
{
    if (rb_changed) {
	__riscv_fence();
	ESP_SPI_IRQ_SET = 1 << EL_UIRQ_RINGBUF;
	rb_changed = false;
    }
}

static intptr_t esp_request_call(enum esp_request_type type,
				 enum esplink_ringbuf_user ring,
				 void *data, size_t len)
{
    struct esp_request req = {
	.done = NOTIFIER_INIT, .type = type, .ring = ring,
	.data = data, .len = len,
	.result = type == ESP_GETC || type == ESP_PUTC ? -1 : 0
    };
    if (!in_user_mode())
	return req.result;
    if (this_context() == ESP_THREAD) {
	esp_request_process(&req);
	esp_ring_notify();
	return req.result;
    }
    rmutex_get(&esp_mutex);
    *esp_request_tail = &req;
    esp_request_tail = &req.next;
    rmutex_put(&esp_mutex);
    notifier_send(&esp_event, ESP_EVENT_REQUEST);
    notifier_wait(&req.done, ESP_DONE, ESP_DONE);
    return req.result;
}

size_t esp_rb_read(enum esplink_ringbuf_user ring, void *data, size_t len)
{
    return len ? esp_request_call(ESP_READ, ring, data, len) : 0;
}

size_t esp_rb_write(enum esplink_ringbuf_user ring,
		    const void *data, size_t len)
{
    return len ? esp_request_call(ESP_WRITE, ring, (void *)data, len) : 0;
}

size_t esp_rb_read_some(enum esplink_ringbuf_user ring, void *data, size_t len)
{
    return len ? esp_request_call(ESP_READ_SOME, ring, data, len) : 0;
}

size_t esp_rb_write_some(enum esplink_ringbuf_user ring, const void *data, size_t len)
{
    return len ? esp_request_call(ESP_WRITE_SOME, ring, (void *)data, len) : 0;
}

struct esplink_netdev esp_netdev_state(void)
{
    struct esplink_netdev state = {0};
    esp_request_call(ESP_NETDEV_STATE, EL_RB_NETDEV, &state, 0);
    return state;
}

void esp_netdev_request(uint32_t request)
{
    esp_request_call(ESP_NETDEV_REQUEST, EL_RB_NETDEV, NULL, request);
}

int esp_rb_getc(enum esplink_ringbuf_user ring)
{
    return esp_request_call(ESP_GETC, ring, NULL, 0);
}

int esp_rb_putc(enum esplink_ringbuf_user ring, uint8_t data)
{
    return esp_request_call(ESP_PUTC, ring, NULL, data);
}

enum ringbuf_status esp_rb_status(enum esplink_ringbuf_user ring)
{
    return esp_request_call(ESP_STATUS, ring, NULL, 0);
}

static __preserve_none void esp_service(void *arg __unused)
{
    _Static_assert(ESP_THREAD > ABC_THREAD && ESP_THREAD <= MAX_THREAD,
		   "ESP service must have lower priority than ABC service");
    for (;;) {
	uint32_t events = notifier_wait(&esp_event, ESP_EVENT_ALL, ESP_EVENT_ALL);
	if (events & ESP_EVENT_IRQ) {
	    if (ESP_CPU_IRQ)
		esp_process_irq();
	    unmask_irq(ESP_IRQ);
	}
	struct esp_request *done[8];
	size_t count = 0;
	while (count < ARRAY_SIZE(done)) {
	    rmutex_get(&esp_mutex);
	    struct esp_request *req = esp_requests;
	    if (req) {
		esp_requests = req->next;
		if (!esp_requests)
		    esp_request_tail = &esp_requests;
	    }
	    rmutex_put(&esp_mutex);
	    if (!req)
		break;
	    esp_request_process(req);
	    done[count++] = req;
	}
	esp_ring_notify();
	rmutex_get(&esp_mutex);
	bool pending = !!esp_requests;
	rmutex_put(&esp_mutex);
	if (pending)
	    notifier_send(&esp_event, ESP_EVENT_REQUEST);
	for (size_t i = 0; i < count; i++)
	    notifier_send(&done[i]->done, ESP_DONE);
    }
}

/* Get the configuration from ESP in the first place */
static void esp_get_config(void)
{
    /* Let ESP know we are ready... */
    ESP_SPI_IRQ_SET = (1 << EL_DIRQ_HELLO);

    /* Wait for ESP to send hello, then configuration */
    notifier_wait(&config_done, ESP_DONE, ESP_DONE);
}

void esp_init(void)
{
    static char __dram_data esp_signature[] = "Hej tomtebuggar slå i glasen!";

    ESP_CPU_IRQ                = 0;
    ESP_SPI_IRQ                = 0;
    config_done = NOTIFIER_INIT;
    esp_event = NOTIFIER_INIT;
    ota_done = NOTIFIER_INIT;
    netdev = (struct esplink_netdev){0};
    esp_mutex = RMUTEX_INIT;
    ota_mutex = RMUTEX_INIT;

    memset(&esplink_head, 0, sizeof esplink_head);

    esplink_head.hlen          = sizeof esplink_head;
    esplink_head.board.cfg     = SYS_BOARDCFG;
    memcpy(esplink_head.signature, esp_signature, sizeof esp_signature);

    esplink_head.board_info    = &board_info_raw;
    esplink_head.tsync         = &tsync;
    esplink_head.ota           = &ota;
    esplink_head.netdev        = &netdev;
    esplink_head.rpc           = rpc_init();
    esplink_head.cfg.buf       = &config_buf;
    esplink_head.cfg.buflen    = sizeof config_buf;

    esplink_rb_init();

    esplink_head.magic         = ESPLINK_HEAD_MAGIC;

    __riscv_fence();
    ESP_SPI_IRQ                = (1 << EL_UIRQ_READY);

    launch_thread(ESP_THREAD, esp_service, NULL);
    unmask_irq(ESP_IRQ);

    esp_get_config();
}
