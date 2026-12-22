/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <sched.h>

static void *service(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&notify_mutex);
    for (;;) {
        while (!notified)
            pthread_cond_wait(&notify_cond, &notify_mutex);
        notified = false;
        bool stop = stopping;
        pthread_mutex_unlock(&notify_mutex);
        fpga_process_requests();
        if (stop)
            return NULL;
        pthread_mutex_lock(&notify_mutex);
    }
}

static struct esplink_head remote;
static void restart(void *arg) { esplink_start(arg); }
static void poll_link(void *arg) { (void)arg; esplink_poll(); }
static void reset_link(void)
{
    fpga_service_call(restart, NULL);
    fpga_service_call(restart, &remote);
}

static void *blocked_read(void *arg)
{
    char *data = arg;
    return (void *)(uintptr_t)esplink_read(EL_RB_CONFIG, data, 4, 4, true);
}

static void *blocked_write(void *arg)
{
    return (void *)(uintptr_t)esplink_write(EL_RB_CONFIG, arg, 1, 1, true);
}

static void wait_blocked(unsigned before)
{
    while (atomic_load(&waits) == before)
        sched_yield();
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    fpga_requests = calloc(1, sizeof *fpga_requests);
    pthread_mutex_init(&fpga_requests->mutex, NULL);
    esplink_init();
    pthread_create(&fpga_task, NULL, service, NULL);
    rb_desc[0].dstr = (struct esplink_ringbuf){ rb_buf[0][0], 4096 };
    rb_desc[0].ustr = (struct esplink_ringbuf){ rb_buf[0][1], 4096 };
    remote.rb = (struct esplink_ringbuf_head) {
        1, rb_desc, rb_dstr, rb_ustr
    };
    remote.board_info = &board_info;
    reset_link();

    /* Descriptor caching must not dereference the remote table later. */
    rb_desc[0].dstr.size = 0;
    unsigned before = transactions;
    assert(esplink_write(0, "abcd", 4, 0, true) == 4);
    assert(transactions == before + 2);
    rb_desc[0].dstr.size = 4096;
    assert(rb_ustr[0].head == 4 && rb_dstr[0].head == 0);
    char buf[4096], payload[4096];
    assert(esp_rb_read_direct(0, buf, 4) == 4);
    assert(!memcmp(buf, "abcd", 4));
    assert(rb_dstr[0].tail == 4);
    puts("PASS: cached descriptors, empty write, pointer ownership, paired transfer");

    memset(payload, 0xa5, sizeof payload);
    reset_link();
    assert(esplink_write(0, payload, sizeof payload, 0, true) == sizeof payload);
    assert(esplink_write(0, "x", 1, 0, false) == 0);
    assert(esp_rb_read_direct(0, buf, sizeof buf) == sizeof buf);
    assert(!memcmp(buf, payload, sizeof buf));
    assert(esplink_write(0, "x", 1, 0, false) == 1);
    assert(esp_rb_getc_direct(0) == 'x');
    assert(esp_rb_getc_direct(0) == -1);
    puts("PASS: full capacity, backpressure, exact-size atomic transfer");

    reset_link();
    assert(esplink_write(0, payload, sizeof payload, 0, true) == sizeof payload);
    pthread_t writer;
    unsigned waiting = atomic_load(&waits);
    pthread_create(&writer, NULL, blocked_write, "z");
    wait_blocked(waiting);
    assert(esp_rb_getc_direct(0) == 0xa5);
    fpga_service_call(poll_link, NULL);
    void *result;
    pthread_join(writer, &result);
    assert((uintptr_t)result == 1);
    assert(esp_rb_read_direct(0, buf, sizeof buf) == sizeof buf);
    assert(buf[sizeof buf - 1] == 'z');
    puts("PASS: a single freed byte wakes a blocked writer at the exact threshold");

    reset_link();
    rb_dstr[0].tail = rb_ustr[0].head = UINT32_MAX - 7;
    rb_dstr[0].head = rb_ustr[0].tail = UINT32_MAX - 7;
    reset_link();
    before = transactions;
    assert(esplink_write(0, "0123456789abcdef", 16, 0, true) == 16);
    assert(transactions == before + 3);
    assert(rb_ustr[0].head == 8);
    assert(esp_rb_read_direct(0, buf, 16) == 16);
    assert(!memcmp(buf, "0123456789abcdef", 16));
    assert(esp_rb_write_direct(0, "fedcba9876543210", 16) == 16);
    assert(esplink_read(0, buf, 16, 0, true) == 16);
    assert(!memcmp(buf, "fedcba9876543210", 16));
    assert(rb_ustr[0].tail == 8);
    puts("PASS: buffer and uint32 counter wrap in both directions");

    reset_link();
    assert(esp_rb_putc_direct(0, 'q') >= 0);
    assert(esp_rb_status_direct(0) & RB_TXFREE);
    assert(esplink_read(0, buf, 2, 0, true) == 0);
    assert(rb_ustr[0].tail == rb_dstr[0].head - 1);
    assert(esplink_read(0, buf, 1, 0, false) == 1 && buf[0] == 'q');
    assert(esplink_write(0, payload, 4097, 0, true) == 0);
    puts("PASS: atomic shortage leaves counters unchanged; oversized request rejected");

    pthread_t reader;
    waiting = atomic_load(&waits);
    pthread_create(&reader, NULL, blocked_read, buf);
    wait_blocked(waiting);
    assert(esp_rb_write_direct(0, "wake", 4) == 4);
    fpga_service_call(poll_link, NULL);
    pthread_join(reader, &result);
    assert((uintptr_t)result == 4 && !memcmp(buf, "wake", 4));
    puts("PASS: service polling wakes a blocked atomic reader at its threshold");

    waiting = atomic_load(&waits);
    pthread_create(&reader, NULL, blocked_read, buf);
    wait_blocked(waiting);
    reset_link();
    assert(xEventGroupClearBits(esplink_filled, 0) & ELQUEUE_UL(0));
    pthread_join(reader, &result);
    assert((uintptr_t)result == 0);
    assert(esplink_write(0, "new", 3, 0, false) == 3);
    assert(esp_rb_read_direct(0, buf, 3) == 3);
    assert(!memcmp(buf, "new", 3));
    puts("PASS: restart cancels blocked I/O without holding worker locks");

    rb_desc[0].ustr = (struct esplink_ringbuf){0};
    reset_link();
    assert(esplink_write(0, "one-way", 7, 0, true) == 7);
    assert(esplink_read(0, buf, 1, 1, false) == 0);
    assert(esp_rb_read_direct(0, buf, 7) == 7);
    assert(!memcmp(buf, "one-way", 7));
    puts("PASS: unused ring directions remain supported without blocking");

    struct esplink_netdev state = {0};
    remote.netdev = &state;
    remote.rb.count = EL_RB_COUNT;
    rb_desc[EL_RB_NETDEV].dstr =
        (struct esplink_ringbuf){ rb_buf[EL_RB_NETDEV][0], 4096 };
    rb_desc[EL_RB_NETDEV].ustr =
        (struct esplink_ringbuf){ rb_buf[EL_RB_NETDEV][1], 4096 };
    reset_link();
    assert(esp_rb_putc_direct(EL_RB_NETDEV, 'q') >= 0);
    unsigned generation = esplink_generation();
    state.request = 3;
    uint32_t request;
    assert(esplink_netdev_request(generation, &request) && request == 3);
    assert(!esplink_netdev_begin(generation, 1, false));
    uint32_t session = esplink_netdev_begin(generation, request, false);
    assert(session && state.generation == session && !state.connected &&
           state.connecting);
    assert(rb_ustr[EL_RB_NETDEV].tail == rb_dstr[EL_RB_NETDEV].head);
    assert(!esplink_netdev_ready(generation, session));
    assert(!esplink_netdev_connect(generation, session, true));
    state.ack = session;
    assert(esplink_netdev_ready(generation, session));
    assert(esplink_netdev_connect(generation, session, true) && state.connected);
    assert(!state.connecting);
    assert(esplink_netdev_ready(generation, session));
    assert(esplink_netdev_write(generation, session, "TCP", 3) == 3);
    assert(esp_rb_read_direct(EL_RB_NETDEV, buf, 3) == 3);
    assert(!memcmp(buf, "TCP", 3));
    assert(esplink_netdev_write(generation, session, "kept", 4) == 4);
    assert(esp_rb_putc_direct(EL_RB_NETDEV, 'r') >= 0);
    reset_link();
    generation = esplink_generation();
    assert(esplink_netdev_begin(generation, request, true) == session);
    assert(esplink_netdev_connect(generation, session, true));
    assert(esp_rb_read_direct(EL_RB_NETDEV, buf, 4) == 4);
    assert(!memcmp(buf, "kept", 4));
    assert(esplink_netdev_read(generation, session, buf, 1) == 1 && buf[0] == 'r');
    puts("PASS: transient link recovery preserves the session and unread bytes in both directions");
    state.request = 4;
    assert(!esplink_netdev_connect(generation, session, true));
    assert(esplink_netdev_connect(generation, session, false) && !state.connected);
    state.request = request;
    uint32_t next = esplink_netdev_begin(generation, request, false);
    assert(next != session && !esplink_netdev_ready(generation, next));
    assert(state.connecting);
    assert(esplink_netdev_connect(generation, next, false) &&
           !state.connected && !state.connecting);
    assert(!esplink_netdev_connect(generation, session, true) && !state.connected);
    assert(!esplink_netdev_write(generation, session, "old", 3));
    reset_link();
    assert(!esplink_netdev_begin(generation, request, false));
    assert(!esplink_netdev_connect(generation, next, true));
    assert(!esplink_netdev_write(generation, next, "old", 3));
    puts("PASS: network session reset, acknowledgement and stale generation rejection");

    rb_desc[0].dstr.size = 4095;
    reset_link();
    assert(esplink_write(0, "x", 1, 0, false) == 0);
    puts("PASS: malformed descriptors leave the ring link offline");

    pthread_mutex_lock(&notify_mutex);
    stopping = true;
    pthread_mutex_unlock(&notify_mutex);
    fpga_notify_from_task(NOTIFY_REQUEST);
    pthread_join(fpga_task, NULL);
    return 0;
}
