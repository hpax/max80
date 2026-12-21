/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
/*
 * The FPGA service task owns descriptors, counters and SPI transactions.
 * Callers serialize each ring direction and wait outside the service task.
 */
#define MODULE "esplink"

#include "common.h"
#include "config.h"
#include "esplink.h"
#include "fpga.h"
#include "boardinfo_esp.h"

#define ELQUEUE_ALL_MASK ((1U << (EL_RB_COUNT * 2)) - 1)
#define RINGBUF_MAX_SIZE 4096

EventGroupHandle_t esplink_filled;

static struct {
    volatile unsigned int ready;
    unsigned int generation;
    struct esplink_ringbuf_head head;
    struct esplink_ringbuf_desc *desc;
    struct esplink_ptrs_dstr *d;
    struct esplink_ptrs_ustr *u;
    volatile struct esplink_netdev *netdev;
    uint32_t session;
    uint32_t request;
    bool connected;
    bool resume;
    SemaphoreHandle_t lock[EL_RB_COUNT][2];
    uint32_t need[EL_RB_COUNT][2];
} elink;

static void esplink_stop(void)
{
    elink.ready = 0;
    elink.connected = false;
    xEventGroupClearBits(esplink_filled, ELWAIT_ONLINE);
    xEventGroupSetBits(esplink_filled, ELQUEUE_ALL_MASK);
}

void esplink_init(void)
{
    esplink_filled = null_check(xEventGroupCreate());
    elink.desc = xmalloc_dma(EL_RB_COUNT * sizeof *elink.desc);
    elink.d = xmalloc_dma(EL_RB_COUNT * sizeof *elink.d);
    elink.u = xmalloc_dma(EL_RB_COUNT * sizeof *elink.u);
    for (size_t i = 0; i < EL_RB_COUNT; i++)
	for (size_t dir = 0; dir < 2; dir++)
	    elink.lock[i][dir] = null_check(xSemaphoreCreateMutex());
}

static void esplink_wake(void)
{
    EventBits_t bits = 0;

    for (size_t i = 0; i < elink.head.count; i++) {
	uint32_t used = elink.u[i].head - elink.d[i].tail;
	if (used <= elink.desc[i].dstr.size &&
	    elink.desc[i].dstr.size - used >= elink.need[i][0])
	    bits |= ELQUEUE_DL(i);
	used = elink.d[i].head - elink.u[i].tail;
	if (used <= elink.desc[i].ustr.size && used >= elink.need[i][1])
	    bits |= ELQUEUE_UL(i);
    }
    xEventGroupSetBits(esplink_filled, bits);
}

void esplink_start(const struct esplink_head *head)
{
    esplink_stop();
    if (!head)
	return;

    bool resume = elink.netdev == head->netdev &&
	elink.head.desc == head->rb.desc &&
	elink.head.dstr == head->rb.dstr && elink.head.ustr == head->rb.ustr &&
	elink.head.count > EL_RB_NETDEV;
    struct esplink_ringbuf_desc saved_desc = {0};
    struct esplink_ptrs_ustr saved_ptrs = {0};
    if (resume) {
	saved_desc = elink.desc[EL_RB_NETDEV];
	saved_ptrs = elink.u[EL_RB_NETDEV];
    }
    elink.resume = false;
    setvar_uint(status_max80_fpga_linkaddr, ESPLINK_HDR_ADDR);
    elink.head = head->rb;
    elink.netdev = head->netdev;
    elink.head.count = Min(head->rb.count, EL_RB_COUNT);
    if (elink.head.count &&
	(!elink.head.desc || !elink.head.dstr || !elink.head.ustr))
	return;

    size_t desc_size = sizeof *elink.desc * elink.head.count;
    size_t ptr_size = sizeof *elink.d * elink.head.count;
    struct fpga_iov iov[2] = {
	{ .cmd = FPGA_CMD_RD, .addr = elink.head.desc,
	  .rdata = elink.desc, .len = desc_size },
	{ .cmd = FPGA_CMD_RD | FPGA_CMD_ACK(EL_UIRQ_RINGBUF),
	  .addr = elink.head.dstr, .rdata = elink.d, .len = ptr_size }
    };
    if (fpga_iov(iov, ARRAY_SIZE(iov)))
	return;

    if (resume && elink.netdev && elink.head.count > EL_RB_NETDEV) {
	/* A link restart need not discard a still-live network stream. */
	struct esplink_netdev state;
	struct fpga_iov status = {
	    .cmd = FPGA_CMD_RD, .addr = elink.netdev,
	    .rdata = &state, .len = sizeof state
	};
	if (fpga_iov(&status, 1))
	    return;
	elink.resume = state.generation == elink.session &&
	    state.ack == elink.session && state.active == elink.request &&
	    state.request == elink.request && !!state.connected &&
	    !memcmp(&saved_desc, &elink.desc[EL_RB_NETDEV], sizeof saved_desc) &&
	    (uint32_t)(saved_ptrs.head - elink.d[EL_RB_NETDEV].tail) <=
		elink.desc[EL_RB_NETDEV].dstr.size &&
	    (uint32_t)(elink.d[EL_RB_NETDEV].head - saved_ptrs.tail) <=
		elink.desc[EL_RB_NETDEV].ustr.size;
    }
    for (size_t i = 0; i < elink.head.count; i++) {
	const struct esplink_ringbuf *desc[2] = {
	    &elink.desc[i].dstr, &elink.desc[i].ustr
	};
	for (size_t dir = 0; dir < 2; dir++) {
	    uint32_t size = desc[dir]->size;
	    elink.need[i][dir] = 1;
	    if (!size && !desc[dir]->start)
		continue;	/* Unused direction */
	    if (!desc[dir]->start || !size || (size & (size - 1)) ||
		size > RINGBUF_MAX_SIZE)
		return;
	}
	elink.u[i].head = elink.d[i].tail;
	elink.u[i].tail = elink.d[i].head;
    }
    if (elink.resume)
	elink.u[EL_RB_NETDEV] = saved_ptrs;
    iov[0] = (struct fpga_iov) {
	.cmd = FPGA_CMD_WR | FPGA_CMD_IRQ(EL_DIRQ_RINGBUF),
	.addr = elink.head.ustr, .wdata = elink.u, .len = ptr_size
    };
    iov[1] = (struct fpga_iov) {
	.cmd = FPGA_CMD_WR | FPGA_CMD_IRQ(EL_DIRQ_BOARDINFO),
	.addr = head->board_info, .wdata = &board_info,
	.len = head->board_info ? sizeof board_info : 0
    };
    if (fpga_iov(iov, ARRAY_SIZE(iov)))
	return;

    if (!++elink.generation)
	elink.generation++;
    elink.ready = elink.generation;
    /* A blocked old-generation caller must not lose the stop wakeup. */
    xEventGroupSetBits(esplink_filled, ELWAIT_ONLINE);
    esplink_wake();
}

void esplink_poll(void)
{
    if (!elink.ready)
	return;
    struct fpga_iov iov = {
	.cmd = FPGA_CMD_RD | FPGA_CMD_ACK(EL_UIRQ_RINGBUF),
	.addr = elink.head.dstr, .rdata = elink.d,
	.len = sizeof *elink.d * elink.head.count
    };
    if (fpga_iov(&iov, 1)) {
	esplink_stop();
	return;
    }
    esplink_wake();
}

struct esplink_request {
    enum esplink_ringbuf_user ring;
    void *data;
    size_t len, transferred;
    unsigned int generation;
    uint32_t session;
    bool write, atomic, failed;
};

static void esplink_transfer(void *arg)
{
    struct esplink_request *req = arg;
    req->transferred = 0;
    if (!elink.ready || req->ring >= elink.head.count ||
	(req->generation && req->generation != elink.ready) ||
	(req->ring == EL_RB_NETDEV &&
	 (!elink.connected || req->session != elink.session))) {
	req->failed = true;
	return;
    }
    req->generation = elink.ready;

    unsigned int ring = req->ring;
    unsigned int dir = !req->write;
    const struct esplink_ringbuf *desc = req->write ?
	&elink.desc[ring].dstr : &elink.desc[ring].ustr;
    if (!desc->size || (req->atomic && req->len > desc->size)) {
	req->failed = true;
	return;
    }
    uint32_t need = req->atomic ? req->len : 1;
    elink.need[ring][dir] = need;
    EventBits_t bit = req->write ? ELQUEUE_DL(ring) : ELQUEUE_UL(ring);
    xEventGroupClearBits(esplink_filled, bit);

    uint32_t pos = req->write ? elink.u[ring].head : elink.u[ring].tail;
    uint32_t used = req->write ? pos - elink.d[ring].tail :
	elink.d[ring].head - pos;
    if (used > desc->size) {
	esplink_stop();
	req->failed = true;
	return;
    }
    uint32_t avail = req->write ? desc->size - used : used;
    if (avail < need) {
	/* Refresh only when the cached peer counter cannot satisfy a request. */
	esplink_poll();
	if (!elink.ready) {
	    req->failed = true;
	    return;
	}
	used = req->write ? pos - elink.d[ring].tail :
	    elink.d[ring].head - pos;
	if (used > desc->size) {
	    esplink_stop();
	    req->failed = true;
	    return;
	}
	avail = req->write ? desc->size - used : used;
	if (avail < need)
	    return;
    }

    size_t len = Min(req->len, avail);
    uint32_t next = pos + len;
    size_t offset = pos & (desc->size - 1);
    size_t first = Min(len, desc->size - offset);
    struct fpga_iov iov[3];
    size_t count = 1;
    iov[0] = (struct fpga_iov) {
	.cmd = req->write ? FPGA_CMD_WR : FPGA_CMD_RD,
	.addr = (char *)desc->start + offset, .len = first
    };
    if (req->write)
	iov[0].wdata = req->data;
    else
	iov[0].rdata = req->data;
    if (first != len) {
	iov[1] = (struct fpga_iov) {
	    .cmd = iov[0].cmd, .addr = desc->start, .len = len - first
	};
	if (req->write)
	    iov[1].wdata = (char *)req->data + first;
	else
	    iov[1].rdata = (char *)req->data + first;
	count++;
    }
    iov[count++] = (struct fpga_iov) {
	.cmd = FPGA_CMD_WR | FPGA_CMD_IRQ(EL_DIRQ_RINGBUF),
	.addr = req->write ? &elink.head.ustr[ring].head :
	    &elink.head.ustr[ring].tail,
	.wdata = &next, .len = sizeof next
    };
    if (fpga_iov(iov, count)) {
	esplink_stop();
	req->failed = true;
	return;
    }
    if (req->write)
	elink.u[ring].head = next;
    else
	elink.u[ring].tail = next;
    req->transferred = len;
    esplink_wake();
}

static size_t esplink_io(enum esplink_ringbuf_user ring, void *data,
			 size_t len, size_t minimum, bool atomic, bool write,
			 unsigned int generation, uint32_t session)
{
    if (!len || ring >= EL_RB_COUNT || !elink.ready)
	return 0;
    size_t total = 0;
    minimum = Min(minimum, len);
    struct esplink_request req = {
	.ring = ring, .data = data, .len = len,
	.write = write, .atomic = atomic,
	.generation = generation, .session = session
    };
    SemaphoreHandle_t lock = elink.lock[ring][!write];
    xSemaphoreTake(lock, portMAX_DELAY);
    while (req.len) {
	fpga_service_call(esplink_transfer, &req);
	if (req.failed)
	    break;
	total += req.transferred;
	req.data = (char *)req.data + req.transferred;
	req.len -= req.transferred;
	if (!req.len)
	    break;
	if (!req.transferred) {
	    if (total >= minimum)
		break;
	    esplink_wait_for(write ? ELQUEUE_DL(ring) : ELQUEUE_UL(ring),
			     false);
	}
    }
    xSemaphoreGive(lock);
    return total;
}

/* Atomic requests publish only after the complete transfer, up to ring size. */
size_t esplink_write(enum esplink_ringbuf_user ring, const void *data,
		     size_t len, size_t mintx, bool atomic)
{
    return esplink_io(ring, (void *)data, len, mintx, atomic, true, 0, 0);
}

size_t esplink_read(enum esplink_ringbuf_user ring, void *data,
		    size_t len, size_t minrx, bool atomic)
{
    return esplink_io(ring, data, len, minrx, atomic, false, 0, 0);
}

size_t esplink_netdev_write(unsigned int generation, uint32_t session,
			    const void *data, size_t len)
{
    return generation && session ?
	esplink_io(EL_RB_NETDEV, (void *)data, len, 0, false, true,
		   generation, session) : 0;
}

size_t esplink_netdev_read(unsigned int generation, uint32_t session,
			   void *data, size_t len)
{
    return generation && session ?
	esplink_io(EL_RB_NETDEV, data, len, 0, false, false,
		   generation, session) : 0;
}

unsigned int esplink_generation(void)
{
    return elink.ready;
}

struct esplink_netdev_request {
    unsigned int generation;
    uint32_t session;
    uint32_t request;
    bool get_request, resume;
    bool begin, connect, connected, ready;
};

static void esplink_netdev_service(void *arg)
{
    struct esplink_netdev_request *req = arg;
    if (!elink.ready || req->generation != elink.ready || !elink.netdev ||
	elink.head.count <= EL_RB_NETDEV)
	return;
    uint32_t command;
    struct fpga_iov control = {
	.cmd = FPGA_CMD_RD, .addr = &elink.netdev->request,
	.rdata = &command, .len = sizeof command
    };
    if (fpga_iov(&control, 1)) {
	esplink_stop();
	return;
    }
    if (req->get_request) {
	req->request = command;
	req->ready = true;
	return;
    }
    if ((req->begin ? command != req->request : command != elink.request) &&
	!(req->connect && !req->connected))
	return;
    if (req->begin) {
	if (req->resume && elink.resume) {
	    req->session = elink.session;
	    return;
	}
	elink.resume = false;
	elink.connected = false;
	esplink_poll();
	if (!elink.ready)
	    return;
	elink.u[EL_RB_NETDEV].tail = elink.d[EL_RB_NETDEV].head;
	if (!++elink.session)
	    elink.session++;
	elink.request = req->request;
	uint32_t state[3] = { elink.session, 0, elink.request };
	struct fpga_iov iov[2] = {
	    { .cmd = FPGA_CMD_WR,
	      .addr = &elink.head.ustr[EL_RB_NETDEV].tail,
	      .wdata = &elink.u[EL_RB_NETDEV].tail, .len = sizeof(uint32_t) },
	    { .cmd = FPGA_CMD_WR | FPGA_CMD_IRQ(EL_DIRQ_RINGBUF),
	      .addr = elink.netdev, .wdata = state, .len = sizeof state }
	};
	if (fpga_iov(iov, ARRAY_SIZE(iov))) {
	    esplink_stop();
	    return;
	}
	req->session = elink.session;
	return;
    }
    if (req->session != elink.session)
	return;
    uint32_t ack;
    struct fpga_iov iov = {
	.cmd = FPGA_CMD_RD, .addr = &elink.netdev->ack,
	.rdata = &ack, .len = sizeof ack
    };
    if (fpga_iov(&iov, 1)) {
	esplink_stop();
	return;
    }
    if (ack != req->session && (!req->connect || req->connected))
	return;
    if (req->connect) {
	uint32_t connected = req->connected;
	iov = (struct fpga_iov) {
	    .cmd = FPGA_CMD_WR | FPGA_CMD_IRQ(EL_DIRQ_RINGBUF),
	    .addr = &elink.netdev->connected,
	    .wdata = &connected, .len = sizeof connected
	};
	if (fpga_iov(&iov, 1)) {
	    esplink_stop();
	    return;
	}
	elink.connected = req->connected;
    }
    req->ready = true;
}

bool esplink_netdev_request(unsigned int generation, uint32_t *request)
{
    struct esplink_netdev_request req = {
	.generation = generation, .get_request = true
    };
    fpga_service_call(esplink_netdev_service, &req);
    if (req.ready)
	*request = req.request;
    return req.ready;
}

uint32_t esplink_netdev_begin(unsigned int generation, uint32_t request,
			     bool resume)
{
    struct esplink_netdev_request req = {
	.generation = generation, .request = request, .begin = true,
	.resume = resume
    };
    fpga_service_call(esplink_netdev_service, &req);
    return req.session;
}

bool esplink_netdev_ready(unsigned int generation, uint32_t session)
{
    struct esplink_netdev_request req = {
	.generation = generation, .session = session
    };
    fpga_service_call(esplink_netdev_service, &req);
    return req.ready;
}

bool esplink_netdev_connect(unsigned int generation, uint32_t session,
			    bool connected)
{
    struct esplink_netdev_request req = {
	.generation = generation, .session = session,
	.connect = true, .connected = connected
    };
    fpga_service_call(esplink_netdev_service, &req);
    return req.ready;
}
