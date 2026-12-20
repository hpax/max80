/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include "esplink.h"

#define Min(a,b) ((a) < (b) ? (a) : (b))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define null_check(a) (a)
#define portMAX_DELAY 0
#define pdTRUE 1
#define ESP_ERR_INVALID_ARG 1
#define status_max80_fpga_linkaddr 0
#define NOTIFY_REQUEST 16
typedef unsigned EventBits_t;
typedef int esp_err_t;
typedef pthread_t TaskHandle_t;

typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    unsigned count;
} StaticSemaphore_t;
typedef StaticSemaphore_t *SemaphoreHandle_t;
typedef StaticSemaphore_t *EventGroupHandle_t;
extern EventGroupHandle_t esplink_filled;
typedef struct {
    pthread_mutex_t mutex;
    void *items[8];
    unsigned head, tail, count;
} *QueueHandle_t;

static pthread_t fpga_task;
static pthread_mutex_t notify_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t notify_cond = PTHREAD_COND_INITIALIZER;
static bool notified, stopping;
static _Atomic unsigned waits;
static unsigned transactions, publications;
static uint32_t board_info;

struct fpga_iov {
    unsigned cmd;
    union { const volatile void *addr; uintptr_t iaddr; };
    union { const void *wdata; void *rdata; };
    size_t len;
};
static esp_err_t fpga_iov(const struct fpga_iov *, size_t);
static void esplink_wait_for(EventBits_t, bool);

static SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *s)
{
    pthread_mutex_init(&s->mutex, NULL);
    pthread_cond_init(&s->cond, NULL);
    s->count = 0;
    return s;
}
static SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    StaticSemaphore_t *s = calloc(1, sizeof *s);
    xSemaphoreCreateBinaryStatic(s);
    s->count = 1;
    return s;
}
static void xSemaphoreTake(SemaphoreHandle_t s, unsigned timeout)
{
    (void)timeout;
    pthread_mutex_lock(&s->mutex);
    while (!s->count)
        pthread_cond_wait(&s->cond, &s->mutex);
    s->count--;
    pthread_mutex_unlock(&s->mutex);
}
static void xSemaphoreGive(SemaphoreHandle_t s)
{
    pthread_mutex_lock(&s->mutex);
    s->count++;
    pthread_cond_signal(&s->cond);
    pthread_mutex_unlock(&s->mutex);
}
static void vSemaphoreDelete(SemaphoreHandle_t s)
{
    pthread_cond_destroy(&s->cond);
    pthread_mutex_destroy(&s->mutex);
}
static EventGroupHandle_t xEventGroupCreate(void)
{
    StaticSemaphore_t *s = calloc(1, sizeof *s);
    return xSemaphoreCreateBinaryStatic(s);
}
static EventBits_t xEventGroupSetBits(EventGroupHandle_t s, unsigned bits)
{
    pthread_mutex_lock(&s->mutex);
    s->count |= bits;
    pthread_cond_broadcast(&s->cond);
    unsigned result = s->count;
    pthread_mutex_unlock(&s->mutex);
    return result;
}
static EventBits_t xEventGroupClearBits(EventGroupHandle_t s, unsigned bits)
{
    pthread_mutex_lock(&s->mutex);
    unsigned result = s->count;
    s->count &= ~bits;
    pthread_mutex_unlock(&s->mutex);
    return result;
}
static void *xmalloc_dma(size_t size) { return calloc(1, size); }
static void setvar_uint(unsigned key, unsigned value)
{
    (void)key; (void)value;
}
static TaskHandle_t xTaskGetCurrentTaskHandle(void) { return pthread_self(); }
static void fpga_notify_from_task(unsigned flags)
{
    (void)flags;
    pthread_mutex_lock(&notify_mutex);
    notified = true;
    pthread_cond_signal(&notify_cond);
    pthread_mutex_unlock(&notify_mutex);
}
static void xQueueSend(QueueHandle_t q, const void *item, unsigned timeout)
{
    (void)timeout;
    pthread_mutex_lock(&q->mutex);
    assert(q->count < ARRAY_SIZE(q->items));
    q->items[q->head++ & 7] = *(void * const *)item;
    q->count++;
    pthread_mutex_unlock(&q->mutex);
}
static bool xQueueReceive(QueueHandle_t q, void *item, unsigned timeout)
{
    (void)timeout;
    pthread_mutex_lock(&q->mutex);
    bool available = !!q->count;
    if (available) {
        *(void **)item = q->items[q->tail++ & 7];
        q->count--;
    }
    pthread_mutex_unlock(&q->mutex);
    return available;
}
static esp_err_t fpga_iov_direct(const struct fpga_iov *v, size_t count)
{
    assert(pthread_equal(pthread_self(), fpga_task));
    assert(count <= 4);
    for (size_t i = 0; i < count; i++) {
        assert(v[i].len <= 4096);
        if (!v[i].len)
            continue;
        transactions++;
        if (v[i].cmd & FPGA_CMD_RD)
            memcpy(v[i].rdata, (const void *)v[i].addr, v[i].len);
        else {
            if (v[i].cmd & FPGA_CMD_IRQ(EL_DIRQ_RINGBUF))
                publications++;
            memcpy((void *)v[i].addr, v[i].wdata, v[i].len);
        }
    }
    return 0;
}

static void esplink_wait_for(EventBits_t bits, bool online)
{
    assert(bits);
    unsigned mask = bits | (online ? ELWAIT_ONLINE : 0);
    EventGroupHandle_t s = esplink_filled;
    pthread_mutex_lock(&s->mutex);
    atomic_fetch_add(&waits, 1);
    while ((s->count & mask) != mask)
        pthread_cond_wait(&s->cond, &s->mutex);
    pthread_mutex_unlock(&s->mutex);
}

#define unlikely(a) (a)
static void __riscv_fence(void) { atomic_thread_fence(memory_order_seq_cst); }
static uint8_t rb_buf[EL_RB_COUNT][2][4096];
static struct esplink_ringbuf_desc rb_desc[EL_RB_COUNT];
static struct esplink_ptrs_dstr rb_dstr[EL_RB_COUNT];
static struct esplink_ptrs_ustr rb_ustr[EL_RB_COUNT];
static bool rb_changed;
enum ringbuf_status {
    RB_RXDATA = 1, RB_TXFREE = 2, RB_SUSPEND = 4, RB_CONNECTED = 8
};
#define RINGBUF_BUF_SIZE 4096
