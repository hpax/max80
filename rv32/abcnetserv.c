#include "common.h"
#include "io.h"
#include "abcio.h"
#include "esp.h"
#include "sys.h"
#include "thread.h"

#define NET_FIFO_SIZE 512
#define NET_FIFO_MASK (NET_FIFO_SIZE - 1)

static __bss_hot struct net_fifo {
    uint32_t head, tail;
    uint8_t data[NET_FIFO_SIZE];
} net_rx, net_tx;
static __bss_hot bool net_connected, net_available, net_loaded;
static uint32_t net_generation;
static __bss_hot uint32_t net_request;
static uint32_t net_published;
static struct abc_dev net_iodev;

static __hot uint32_t net_next_request(bool connect)
{
    uint32_t request = ((net_request + 2) & ~1U) | connect;
    return request ? request : 2;
}

static __hot __noinline void net_refresh(struct abc_dev *dev, bool advance)
{
    if (!net_loaded || advance) {
	net_loaded = net_connected && net_rx.head != net_rx.tail;
	if (net_loaded)
	    dev->inp_data[0] = dev->inp_data_def =
		net_rx.data[net_rx.tail++ & NET_FIFO_MASK];
    }
    uint8_t status = 0xf4;
    status ^= net_loaded;
    status ^= ((uint32_t)(net_tx.head - net_tx.tail) <= NET_FIFO_SIZE - 256) << 1;
    status ^= net_available << 2;
    status ^= net_available << 3;
    dev->inp_data[1] = status;
    if (abc_selected_dev() == dev)
	ABC_INP = dev->inp_data_w;
}

static ABC_CALLBACK(net_out)
{
    if (!(net_request & 1)) {
	net_request = net_next_request(true);
	net_available = true;
	abc_request(ABCEVENT_NET);
    }
    if ((uint32_t)(net_tx.head - net_tx.tail) < NET_FIFO_SIZE)
	net_tx.data[net_tx.head++ & NET_FIFO_MASK] = data;
    net_refresh(dev, false);
}

static ABC_CALLBACK(net_control)
{
    /* C2 starts a fresh stream; C3 closes it. SPI work stays in user mode. */
    net_request = net_next_request(addr == 3);
    net_connected = net_loaded = false;
    net_available = addr == 3;
    net_rx.head = net_rx.tail = net_tx.head = net_tx.tail = 0;
    dev->inp_data[0] = dev->inp_data_def = 0;
    net_refresh(dev, false);
    abc_request(ABCEVENT_NET);
}

static ABC_CALLBACK(net_inp)
{
    net_refresh(dev, true);
}

static struct abc_dev net_iodev = {
    .callback_mask = (1 << 0) | (1 << 3) | (1 << 4) | (1 << 8),
    .inp_en = 3,
    .inp_data[1] = 0xf6,
    .status_first_out_mask = ~0,
    .status_first_inp_mask = ~0,
    .callback_out[0] = net_out,
    .callback_out[3] = net_control,
    .callback_out[4] = net_control,
    .callback_inp[0] = net_inp,
    .name = "netserv"
};

void netserv_config(void)
{
    unsigned int devsel = getvar_uint(config_abc_netserv_devsel);
    if (!getvar_bool(config_abc_netdev_enable))
	devsel = DEVSEL_NONE;
    if (devsel >= DEVSEL_NONE) {
	irqmask_t mask = mask_irq(ABC_IRQ);
	net_connected = net_available = net_loaded = false;
	net_rx.head = net_rx.tail = net_tx.head = net_tx.tail = 0;
	if (net_request & 1)
	    net_request = net_next_request(false);
	net_refresh(&net_iodev, false);
	set_irqs(mask);
    }
    abc_register(&net_iodev, devsel);
}

void netserv_init(void)
{
    netserv_config();
}

/* Keep masked work in TCM, and do not allow a timer-driven context switch. */
static __hot __noinline bool
net_update_state(uint32_t request, uint32_t generation,
		 bool connected, bool available)
{
    irqmask_t mask = disable_irqs();
    bool current = request == net_request;
    if (current) {
	if (generation != net_generation) {
	    net_generation = generation;
	    net_rx.head = net_rx.tail = 0;
	    net_loaded = false;
	    net_iodev.inp_data[0] = net_iodev.inp_data_def = 0;
	}
	net_connected = connected;
	net_available = available;
	net_refresh(&net_iodev, false);
    }
    set_irqs(mask);
    return current;
}

static __hot __noinline bool
net_update_fifos(uint32_t request, uint32_t head, size_t received,
		 uint32_t tail, size_t sent)
{
    irqmask_t mask = disable_irqs();
    bool current = request == net_request;
    bool more = false;
    if (current) {
	net_rx.head = head + received;
	net_tx.tail = tail + sent;
	net_refresh(&net_iodev, false);
	more = (sent && net_tx.head != net_tx.tail) ||
	    (received && NET_FIFO_SIZE - (uint32_t)(net_rx.head - net_rx.tail) >= 128);
    }
    set_irqs(mask);
    return !current || more;
}

void netserv_io_poll(void)
{
    if (!getvar_bool(config_abc_netdev_enable))
	return;
    uint32_t request = net_request;
    if (!request && !net_published)
	return;
    if (request != net_published) {
	esp_netdev_request(request);
	net_published = request;
    }
    struct esplink_netdev state = esp_netdev_state();
    bool connected = !!state.connected && state.generation == state.ack &&
	state.active == request && !!(request & 1) &&
	getvar_bool(config_abc_netdev_enable);
    /* Readiness precedes completion of the asynchronous C2 attempt. */
    bool available = !!(request & 1) &&
	(state.active != request || !!state.connected || !!state.connecting);
    if (!net_update_state(request, state.generation, connected, available)) {
	abc_request(ABCEVENT_NET);
	return;
    }
    if (!connected)
	return;

    uint32_t head = net_rx.head;
    size_t free = NET_FIFO_SIZE - (uint32_t)(head - net_rx.tail);
    size_t received = 0;
    if (free >= 128 || !net_loaded) {
	size_t len = min(free, NET_FIFO_SIZE - (head & NET_FIFO_MASK));
	received = esp_rb_read_some(EL_RB_NETDEV,
				   net_rx.data + (head & NET_FIFO_MASK), len);
    }
    uint32_t tail = net_tx.tail;
    size_t len = min((uint32_t)(net_tx.head - tail),
		     NET_FIFO_SIZE - (tail & NET_FIFO_MASK));
    size_t sent = esp_rb_write_some(EL_RB_NETDEV,
				    net_tx.data + (tail & NET_FIFO_MASK), len);

    if (net_update_fifos(request, head, received, tail, sent))
	abc_request(ABCEVENT_NET);
}
