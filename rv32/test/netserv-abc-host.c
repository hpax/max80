#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "esplink.h"

#define __bss_hot
#define __hot
#define __noinline __attribute__((noinline))
#define min(a,b) ((a) < (b) ? (a) : (b))
#define DEVSEL_NONE 64
#define ABC_IRQ 1
#define config_abc_netdev_enable 1
#define config_abc_netserv_devsel 2
#define ABC_CALLBACK(name) void name(struct abc_dev *dev, uint8_t data __unused, uint8_t addr __unused)
#define __unused __attribute__((unused))
struct abc_dev;
typedef void (*abc_callback_t)(struct abc_dev *, uint8_t, uint8_t);
/* DEVICE_STRUCTURE */
static unsigned int select_code = 61, state_calls, wakeups;
static bool enabled;
static uint32_t ABC_INP;
static struct abc_dev *selected;
static struct esplink_netdev peer;
static uint8_t incoming[4096], outgoing[4096];
static size_t in_len, in_pos, out_len, out_capacity = sizeof outgoing;
typedef unsigned int irqmask_t;
static irqmask_t irq_mask = 0xffff;
static unsigned int masked_sections;
static bool checking_poll;
static irqmask_t mask_irq(unsigned int irq)
{
    irqmask_t old = irq_mask;
    irq_mask &= ~(1U << irq);
    masked_sections++;
    return old;
}
static __unused irqmask_t disable_irqs(void)
{
    irqmask_t old = irq_mask;
    irq_mask = 0;
    masked_sections++;
    return old;
}
static void set_irqs(irqmask_t mask) { irq_mask = mask; }
static struct abc_dev *abc_selected_dev(void)
{
    if (checking_poll)
	assert(!irq_mask); /* A timer must not preempt masked publication. */
    return selected;
}
static void abc_register(struct abc_dev *dev, unsigned int sel)
{
    dev->devsel = sel < DEVSEL_NONE ? sel : DEVSEL_NONE;
    selected = dev->devsel < DEVSEL_NONE ? dev : NULL;
}
static unsigned int getvar_uint(unsigned int var __unused) { return select_code; }
static bool getvar_bool(unsigned int var __unused) { return enabled; }
enum abc_events { ABCEVENT_NET = 2 };
static void abc_request(enum abc_events what)
{
    assert(what == ABCEVENT_NET);
    wakeups++;
}
static struct esplink_netdev esp_netdev_state(void)
{
    assert(irq_mask == 0xffff);
    state_calls++;
    return peer;
}
static void esp_netdev_request(uint32_t request)
{
    assert(irq_mask == 0xffff);
    peer.request = request;
}
static size_t esp_rb_read_some(unsigned int ring, void *data, size_t len)
{
    assert(irq_mask == 0xffff);
    assert(ring == EL_RB_NETDEV);
    len = min(len, in_len - in_pos);
    memcpy(data, incoming + in_pos, len);
    in_pos += len;
    return len;
}
static size_t esp_rb_write_some(unsigned int ring, const void *data, size_t len)
{
    assert(irq_mask == 0xffff);
    assert(ring == EL_RB_NETDEV);
    len = min(len, out_capacity - out_len);
    memcpy(outgoing + out_len, data, len);
    out_len += len;
    return len;
}
/* IMPLEMENTATION */

static void checked_poll(void)
{
    checking_poll = true;
    netserv_io_poll();
    checking_poll = false;
    assert(irq_mask == 0xffff);
}
#define netserv_io_poll checked_poll

int main(void)
{
    netserv_init();
    netserv_io_poll();
    assert(net_iodev.devsel == DEVSEL_NONE && !state_calls);
    enabled = true;
    netserv_config();
    assert(selected == &net_iodev && net_iodev.devsel == 61);
    selected = NULL;
    ABC_INP = 0x00030105;
    peer = (struct esplink_netdev){ .generation = 1, .ack = 1 };
    unsigned int masks_before = masked_sections;
    netserv_io_poll();
    assert(net_iodev.inp_data[1] == 0xf6 && !state_calls);
    assert(masked_sections == masks_before);
    assert(ABC_INP == 0x00030105);
    puts("PASS: enabling an unused netserv does not poll ESP or mask disk IRQs");
    selected = &net_iodev;
    net_control(&net_iodev, 0, 3);
    assert((net_iodev.inp_data[1] & 0x0c) == 0x08 && !net_connected);
    netserv_io_poll();
    assert((peer.request & 1) && net_available && !net_connected);
    peer.active = peer.request;
    peer.connecting = 1;
    netserv_io_poll();
    assert(net_available && !net_connected);
    peer.connecting = 0;
    netserv_io_poll();
    assert(!net_available && net_iodev.inp_data[1] == 0xf6);
    peer.connected = 1;
    netserv_io_poll();
    assert(net_iodev.inp_data[1] == 0xfa);
    memcpy(incoming, "\021\042", 2);
    in_len = 2;
    netserv_io_poll();
    assert(net_iodev.inp_data[0] == 0x11 && net_iodev.inp_data[1] == 0xfb);
    unsigned int before = state_calls;
    net_inp(&net_iodev, 0, 0);
    assert(net_iodev.inp_data[0] == 0x22 && net_iodev.inp_data[1] == 0xfb);
    net_inp(&net_iodev, 0, 0);
    assert(net_iodev.inp_data[1] == 0xfa && state_calls == before);
    assert(ABC_INP == net_iodev.inp_data_w);
    memset(incoming, 0xa5, sizeof incoming);
    in_pos = 0;
    in_len = 129;
    netserv_io_poll();
    assert(net_iodev.inp_data[1] == 0xfb);
    net_inp(&net_iodev, 0, 0);
    assert(net_iodev.inp_data[1] == 0xfb);
    for (unsigned int i = 0; i < 257; i++)
        net_out(&net_iodev, i, 0);
    assert(!(net_iodev.inp_data[1] & 2));
    out_capacity = 17;
    netserv_io_poll();
    assert(out_len == 17 && net_tx.tail == 17 && (net_iodev.inp_data[1] & 2));
    out_capacity = sizeof outgoing;
    netserv_io_poll();
    assert(out_len == 257 && net_tx.head == net_tx.tail);
    for (unsigned int i = 0; i < 257; i++)
        assert(outgoing[i] == (uint8_t)i);
    net_out(&net_iodev, 'x', 0);
    peer.generation = peer.ack = 2;
    peer.connected = 0;
    netserv_io_poll();
    assert(!net_loaded && !net_connected && net_rx.head == net_rx.tail &&
           net_tx.head - net_tx.tail == 1 && net_iodev.inp_data[1] == 0xf6);
    peer.connected = 1;
    netserv_io_poll();
    net_tx.head = net_tx.tail = UINT32_MAX - 3;
    out_len = 0;
    for (unsigned int i = 0; i < 8; i++)
        net_out(&net_iodev, i, 0);
    netserv_io_poll();
    netserv_io_poll();
    assert(out_len == 8 && net_tx.head == 4 && net_tx.tail == 4);
    for (unsigned int i = 0; i < 8; i++)
        assert(outgoing[i] == i);
    net_rx.head = net_rx.tail = UINT32_MAX - 3;
    in_pos = 0;
    in_len = 8;
    for (unsigned int i = 0; i < 8; i++)
        incoming[i] = i;
    netserv_io_poll();
    netserv_io_poll();
    for (unsigned int i = 0; i < 8; i++) {
        assert(net_iodev.inp_data[0] == i);
        net_inp(&net_iodev, 0, 0);
    }
    assert(net_rx.head == 4 && net_rx.tail == 4 && !net_loaded);
    uint32_t previous = peer.request;
    net_control(&net_iodev, 0, 4);
    netserv_io_poll();
    assert(!(peer.request & 1) && peer.request != previous && !net_connected);
    assert(net_tx.head == net_tx.tail && net_rx.head == net_rx.tail);
    previous = peer.request;
    net_out(&net_iodev, 'a', 0);
    netserv_io_poll();
    assert((peer.request & 1) && peer.request != previous && !net_connected &&
           net_tx.head - net_tx.tail == 1);
    peer.active = peer.request;
    out_len = 0;
    netserv_io_poll();
    assert(net_connected && out_len == 1 && outgoing[0] == 'a');
    previous = peer.request;
    net_control(&net_iodev, 0, 3);
    assert(net_available && !net_connected);
    net_out(&net_iodev, 'b', 0);
    netserv_io_poll();
    assert(peer.request != previous && !net_connected &&
           net_tx.head - net_tx.tail == 1);
    peer.active = peer.request;
    out_len = 0;
    netserv_io_poll();
    assert(net_connected && out_len == 1 && outgoing[0] == 'b');
    net_request = UINT32_MAX;
    net_control(&net_iodev, 0, 4);
    assert(net_request == 2);
    assert(!net_available);
    puts("PASS: C2/C3 controls and implicit connect retain the first data byte and reject old sessions");
    puts("PASS: C2 is immediately ready while pending, goes offline on failure, and preserves FT232H polarity");
    puts("PASS: poll publication cannot be timer-preempted; ESP operations remain interruptible");
    select_code = 60;
    netserv_config();
    assert(net_iodev.devsel == 60);
    enabled = false;
    netserv_config();
    assert(net_iodev.devsel == DEVSEL_NONE && !net_connected);
    puts("PASS: ABC registers, watermarks, nonblocking callbacks, FIFO/counter wrap and session discard");
    return 0;
}
