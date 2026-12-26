#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define __hot
#define __noinline __attribute__((noinline))
#define __unused __attribute__((unused))
#define DEVSEL_NONE 64
#define ABC_IRQ 1
#define TTY_IRQ 4
#define TTY_CHANNELS 3
#define config_abc_io_pun80_devsel 1
#define config_abc_io_pun80_enable 2
#define ABC_CALLBACK(name) void name(struct abc_dev *dev, uint8_t data __unused, uint8_t addr __unused)
#define IRQHANDLER(dev,n) void pun_irq(void)
struct abc_dev;
typedef void (*abc_callback_t)(struct abc_dev *, uint8_t, uint8_t);
/* DEVICE_STRUCTURE */

static struct abc_dev *selected;
static unsigned int bus_select = DEVSEL_NONE, select_code = 60;
static bool enabled = true;
static uint32_t ABC_INP;
static uint16_t status, waterctl, irqen, irqpol;
static uint8_t data_reg, incoming[8];
static unsigned int rx_pos, rx_len, data_accesses, status_reads;
static unsigned int mie = 0xffff;
typedef unsigned int irqmask_t;

static uint8_t *mock_data(void)
{
    data_accesses++;
    if (rx_pos < rx_len)
	data_reg = incoming[rx_pos++];
    return &data_reg;
}

static uint16_t *mock_half0(unsigned int index)
{
    switch (index) {
    case 5:
	return &waterctl;
    case 6:
	status_reads++;
	status = (status & ~0x10) | (rx_pos == rx_len ? 0x10 : 0);
	return &status;
    case 7:
	return &irqen;
    default:
	assert(0);
	return NULL;
    }
}

#define IODEVB(dev,index) (*mock_data())
#define IODEVH0(dev,index) (*mock_half0(index))
#define IODEVH1(dev,index) irqpol
/* TTY_REGISTERS */

static irqmask_t mask_irq(unsigned int irq)
{
    irqmask_t old = mie;
    mie &= ~(1U << irq);
    return old;
}
static void unmask_irq(unsigned int irq) { mie |= 1U << irq; }
static __unused void restore_irq(irqmask_t mask, unsigned int irq)
{
    mie = (mie & ~(1U << irq)) | (mask & (1U << irq));
}
static struct abc_dev *abc_selected_dev(void) { return selected; }
static void abc_register(struct abc_dev *dev, unsigned int sel)
{
    dev->devsel = sel;
    if (selected == dev)
	selected = NULL;
    if (sel < DEVSEL_NONE && sel == bus_select)
	selected = dev;
}
static unsigned int getvar_uint(unsigned int var __unused) { return select_code; }
static bool getvar_bool(unsigned int var __unused) { return enabled; }
void pun80_config(void);
/* IMPLEMENTATION */

static void select_pun(void)
{
    bus_select = pun80_iodev.devsel;
    selected = &pun80_iodev;
    assert(pun80_iodev.callback_mask & (1 << 1));
    assert(pun80_iodev.callback_out[1]);
    pun80_iodev.callback_out[1](selected, bus_select, 1);
}

int main(void)
{
    ABC_INP = 0x12345678;
    status = TTY_STATUS_RX_LOW | TTY_STATUS_USB_CONFIG | TTY_STATUS_DTR_IN;
    pun80_init();
    assert(pun80_iodev.devsel == 60 && !selected);
    assert(!status_reads && !data_accesses && ABC_INP == 0x12345678);
    pun_irq();
    assert(!irqen && !status_reads && !data_accesses);

    select_pun();
    assert(irqen == PUN_IRQ_MASK && pun80_iodev.inp_data[1] == 0xfa);
    assert(ABC_INP == pun80_iodev.inp_data_w);
    selected = NULL;
    bus_select = 36;
    ABC_INP = 0x00030153;
    unsigned int before = status_reads;
    pun_irq();
    assert(!irqen && status_reads == before && !data_accesses);
    assert(ABC_INP == 0x00030153);
    puts("PASS: unselected PUN80 neither reads its FIFO nor updates disk input");

    incoming[0] = 'A';
    rx_len = 1;
    select_pun();
    assert(irqen == PUN_IRQ_MASK && data_accesses == 1);
    assert(pun80_iodev.inp_data[0] == 'A' && pun80_iodev.inp_data[1] == 0xfb);
    selected = NULL;
    bus_select = 36;
    pun_irq();
    assert(!irqen && data_accesses == 1);
    select_pun();
    assert(irqen == PUN_IRQ_MASK && data_accesses == 1);
    assert(pun80_iodev.inp_data[0] == 'A');
    incoming[1] = 'B';
    incoming[2] = 'C';
    rx_len = 3;
    pun_irq();
    assert(data_accesses == 1 && pun80_iodev.inp_data[0] == 'A');
    pun80_iodev.callback_inp[0](selected, 'A', 0);
    assert(data_accesses == 2 && pun80_iodev.inp_data[0] == 'B');
    pun80_iodev.callback_inp[0](selected, 'B', 0);
    assert(data_accesses == 3 && pun80_iodev.inp_data[0] == 'C');
    pun80_iodev.callback_inp[0](selected, 'C', 0);
    assert(data_accesses == 3 && pun80_iodev.inp_data[1] == 0xfa);
    pun80_iodev.callback_out[0](selected, 'D', 0);
    assert(data_reg == 'D' && ABC_INP == pun80_iodev.inp_data_w);
    puts("PASS: selection refreshes status, rearms USB IRQs and preserves byte advancement");

    enabled = false;
    pun80_config();
    assert(!selected && !irqen && pun80_iodev.devsel == DEVSEL_NONE);
    enabled = true;
    pun80_config();
    assert(selected == &pun80_iodev && irqen == PUN_IRQ_MASK);
    assert(ABC_INP == pun80_iodev.inp_data_w && mie == 0xffff);
    puts("PASS: disabling masks USB IRQs and re-enabling a selected device refreshes it");
    return 0;
}
