#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define __unused __attribute__((unused))
#define __hot
#define __sbss
#define __bss_hot
#define __sdata
#define unlikely(x) (x)
#define container_of(p,t,m) ((t *)((char *)(p) - offsetof(t,m)))
#define INTERLEAVE 0
#define FORMAT_SUPPORT 0
#define CONTROLLER_TYPES 1
#define DEVSEL_NONE 64
#define ABC_IRQ 1
#define ABC_BUSY_BUSCHG 0xf000
#define ABCEVENT_BUSIO 1
#define FILESYSTEM_POLL 1
#define TIMER_HZ 64
#define SYNC_TIME TIMER_HZ
#define STA_NOINIT 1
#define ABC_STATUS_LIVE 1
#define ABC_STATUS_800 2
#define LED_ABCBUS 1
#define LED_DISKIO 2
#define IRQHANDLER(dev,n) void irqhandler_##dev##_##n(void)
#define ABC_CALLBACK(name) void name(struct abc_dev *dev, \
    uint8_t data __unused, uint8_t addr __unused)
struct abc_dev;
typedef void (*abc_callback_t)(struct abc_dev *, uint8_t, uint8_t);
typedef unsigned int irqmask_t;
typedef unsigned int UINT;
typedef uint32_t DWORD;
typedef struct { unsigned int unused; } FIL;
typedef int FRESULT;
#define FR_OK 0
enum sysvar_enum { config_unused };

/* DEVICE_STRUCTURE */
/* DISK_STRUCTURE */

static uint32_t ABC_INP, ABC_BUSY_STATUS, ABC_OUT_ADDR, ABC_OUT_DATA;
static uint32_t ABC_BUSY, ABC_BUSY_MASK;
#define ABC_INP0_DATA (((uint8_t *)&ABC_INP)[0])
#define ABC_INP1_DATA (((uint8_t *)&ABC_INP)[1])
/* DEVICE_HELPERS */

static struct ctl_state controllers[CONTROLLER_TYPES];
static unsigned int ABC_STATUS = ABC_STATUS_LIVE;
static struct { unsigned int status; } sdc;
static unsigned int reads, writes, wakeups, reset_in_read, reset_in_write;
static irqmask_t irq_enabled = 1;
static void (*on_unmask)(void);
static void host_out(unsigned int addr, uint8_t value);
static irqmask_t mask_irq(unsigned int irq)
{
    assert(irq == ABC_IRQ);
    irqmask_t old = irq_enabled;
    irq_enabled = 0;
    return old;
}
static void set_irqs(irqmask_t mask)
{
    irq_enabled = mask;
    if (mask && on_unmask) {
	void (*hook)(void) = on_unmask;
	on_unmask = NULL;
	hook();
    }
}
static void abc_request(unsigned int events) { assert(events == ABCEVENT_BUSIO); }
static void filesystem_request(unsigned int events)
{
    assert(events == FILESYSTEM_POLL);
    wakeups++;
}
static uint32_t timer_count(void) { return 0; }
static unsigned int sdcard_init(void) { return 0; }
static unsigned int sdcard_present_poll(void) { return 0; }
static void mount_disk(void) {}
static bool is_abc800(void) { return false; }
static void set_led(unsigned int n __unused, bool value __unused) {}
static void con_puts(const char *s __unused) {}
static void unmount_drives(struct ctl_state *s __unused) {}
static void init_drives(struct ctl_state *s) { s->initialized = true; }
static void sync_drives(struct ctl_state *s __unused) {}
static struct drive_state *cur_drv_mutable(struct ctl_state *s)
{
    return &s->drv[0];
}
static bool cur_sector_valid(struct ctl_state *s __unused) { return true; }
static unsigned int file_pos(struct ctl_state *s __unused) { return 0; }
static FRESULT f_lseek(FIL *f __unused, unsigned int pos __unused)
{
    assert(irq_enabled);
    return FR_OK;
}
static FRESULT f_read(FIL *f __unused, void *buf, UINT len, UINT *done)
{
    assert(irq_enabled);
    /* UFD-DOS 6153 must keep waiting while the sector is being loaded. */
    assert((ABC_INP1_DATA & 5) == 5);
    reads++;
    if (reset_in_read)
	host_out(reset_in_read, 0);
    memset(buf, 0xa5, len);
    *done = len;
    return FR_OK;
}
static FRESULT f_write(FIL *f __unused, const void *buf, UINT len, UINT *done)
{
    assert(irq_enabled);
    writes++;
    assert(len == 256 && ((const uint8_t *)buf)[0] == 0x5a);
    if (reset_in_write)
	host_out(reset_in_write, 0);
    *done = len;
    return FR_OK;
}

/* IMPLEMENTATION */

static void host_out(unsigned int addr, uint8_t value)
{
    assert(irq_enabled);
    if (!(event_mask(abc_selected_dev()) & (1U << addr)))
	return;
    ABC_BUSY_STATUS = 1U << addr;
    ABC_OUT_ADDR = addr;
    ABC_OUT_DATA = value;
    irqmask_t old = mask_irq(ABC_IRQ);
    irqhandler_abc_0();
    set_irqs(old);
}
static uint8_t host_in(void)
{
    assert(irq_enabled && (ABC_INP1_DATA & AS_READY));
    uint8_t value = ABC_INP0_DATA;
    ABC_BUSY_STATUS = 0x100;
    irqmask_t old = mask_irq(ABC_IRQ);
    irqhandler_abc_0();
    set_irqs(old);
    return value;
}
static void command(uint8_t op)
{
    const uint8_t bytes[4] = { op, 0, 0, 0 };
    for (unsigned int i = 0; i < sizeof bytes; i++) {
	assert((ABC_INP1_DATA & 3) == 1);
	host_out(0, bytes[i]);
    }
    assert(!memcmp(controllers[0].k, bytes, sizeof bytes));
    assert(controllers[0].pending == PEND_IO);
}
static void stopped(void)
{
    struct abc_dev *d = &controllers[0].iodev;
    assert(!(d->inp_data[1] & AS_READY));
    assert(d->inp_data[1] && d->inp_data[1] != 0xff);
    assert(!d->out_cnt && !d->inp_cnt);
    assert(d->callback_mask == IDLE_CALLBACK_MASK);
    assert(ABC_INP1_DATA == d->inp_data[1]);
}
static void restart(void) { host_out(2, 0); }
static void new_command(void) { command(3); }
static void reset_fixture(void)
{
    struct ctl_state *s = controllers;
    memset(s, 0, sizeof *s);
    struct abc_dev *d = &s->iodev;
    _abc_selected_dev = d;
    abc_device[0] = d;
    d->callback_out[0] = abcdisk_callback_out_inp;
    d->callback_inp[0] = abcdisk_callback_out_inp;
    d->callback_out[2] = abcdisk_callback_restart;
    d->callback_out[4] = abcdisk_callback_rst;
    d->callback_rst = abcdisk_callback_rst;
    d->status_first_out_mask = (uint8_t)~AS_CMD;
    d->status_first_inp_mask = (uint8_t)~AS_CMD;
    d->callback_mask = IDLE_CALLBACK_MASK;
    s->initialized = true;
    s->drv[0].flags = DF_MOUNTED;
    reads = writes = reset_in_read = reset_in_write = wakeups = 0;
    on_unmask = NULL;
    irq_enabled = 1;
    disk_reset_state(s);
    abcdisk_io_poll();
}

int main(void)
{
    for (unsigned int reset = 2; reset <= 4; reset += 2) {
	for (unsigned int partial = 0; partial < 4; partial++) {
	    reset_fixture();
	    for (unsigned int i = 0; i < partial; i++)
		host_out(0, 0xff);
	    host_out(reset, 0);
	    stopped();
	    assert(wakeups);
	    /* Even an unsolicited OUT must not enter the abandoned queue. */
	    host_out(0, 0xfe);
	    stopped();
	    abcdisk_io_poll();
	    command(3);
	    abcdisk_io_poll();
	    assert(reads == 1 && controllers[0].iodev.inp_cnt == 256);
	    /* UFD-DOS 6153 and 618c: not command state, data ready. */
	    for (unsigned int i = 0; i < 256; i++) {
		assert((ABC_INP1_DATA & 0x85) == 1);
		assert(host_in() == 0xa5);
	    }
	    assert(!(ABC_INP1_DATA & 0x80));
	    abcdisk_io_poll();
	    assert(ABC_INP1_DATA & 0x80); /* UFD-DOS 619d: command complete. */
	    assert(ABC_INP1_DATA == (AS_CMD|AS_WRITE|AS_READY));
	    assert(!host_in());
	}

	for (unsigned int op = 2; op <= 4; op += 2) {
	    reset_fixture();
	    command(op);
	    abcdisk_io_poll();
	    if (op == 2)
		host_in();
	    else
		host_out(0, 0x5a);
	    host_out(reset, 0);
	    stopped();
	    abcdisk_io_poll();
	    assert(controllers[0].iodev.out_cnt == 4);
	}

	reset_fixture();
	command(3);
	host_out(reset, 0); /* Reset supersedes an old completion, not a new one. */
	abcdisk_io_poll();
	assert(!reads && !controllers[0].pending);

	reset_fixture();
	command(3);
	reset_in_read = reset;
	abcdisk_io_poll();
	assert(reads == 1);
	stopped();
	abcdisk_io_poll();
	assert(controllers[0].iodev.out_cnt == 4);

	reset_fixture();
	command(12);
	abcdisk_io_poll();
	for (unsigned int i = 0; i < 256; i++)
	    host_out(0, 0x5a);
	reset_in_write = reset;
	abcdisk_io_poll();
	assert(writes == 1);
	stopped();
	abcdisk_io_poll();
	assert(controllers[0].iodev.out_cnt == 4);
    }

    reset_fixture();
    command(3);
    on_unmask = restart; /* C1 immediately after pending is consumed. */
    abcdisk_io_poll();
    assert(!reads);
    stopped();
    abcdisk_io_poll();

    reset_fixture();
    restart();
    on_unmask = new_command; /* New bytes arrive as reset publishes READY. */
    abcdisk_io_poll();
    assert(!reads && controllers[0].pending == PEND_IO);
    abcdisk_io_poll();
    assert(reads == 1 && controllers[0].iodev.inp_cnt == 256);

    struct abc_dev other = { .callback_mask = IDLE_CALLBACK_MASK };
    struct ctl_state other_state = { .iodev = other };
    uint32_t selected_data = ABC_INP;
    abcdisk_callback_rst(&other_state.iodev, 0, 7);
    assert(ABC_INP == selected_data && other_state.pending == PEND_RESET);

    irq_enabled = 0;
    abcdisk_io_poll();
    assert(!irq_enabled);
    irq_enabled = 1;

    reset_fixture();
    command(3);
    ABC_STATUS = 0; /* A host transition supersedes the pending command. */
    abcdisk_io_poll();
    assert(!reads && !controllers[0].pending);
    puts("PASS: deferred C1/C3, partial commands, in-flight reads/writes, "
	 "reset publication and IRQ masking");
}
