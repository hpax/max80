/*
 * abcio.c
 *
 * Handle ABC-bus I/O operations
 */

#include "fw.h"
#include "io.h"
#include "irq.h"
#include "abcio.h"

static struct abc_dev *abc_device[64];
static struct abc_dev *selected_dev;
static uint8_t abc_devsel = -1;

/* Not inlining this makes the code larger...! */
static inline __attribute__((always_inline))
void abc_select(struct abc_dev *dev)
{
    selected_dev = dev;
    if (!dev) {
	ABC_BUSY_MASK = 0x0082;	/* Only RST# and CS# */
	ABC_INP = 0;
    } else {
	ABC_BUSY_MASK = dev->callback_mask | 0x0082;
	ABC_INP = dev->inp_data_w;
    }
}

IRQHANDLER(abc)
{
    unsigned int what = ABC_BUSY_STATUS;
    unsigned int callback =
	selected_dev ? (what & selected_dev->callback_mask) : 0;

    if (what & 0xff) {
	unsigned int addr = ABC_OUT_ADDR;
	unsigned int data = ABC_OUT_DATA;

	switch (addr) {
	case 0:
	    if (selected_dev->out_cnt--) {
		*selected_dev->out_buf++ = data;
		selected_dev->inp_data[1] &= selected_dev->status_first_out_mask;
		ABC_INP1_DATA = selected_dev->inp_data[1];
		if (selected_dev->out_cnt)
		    callback &= ~1;
	    }

	    /* fall through */
	case 2 ... 5:
	    selected_dev->out_data[addr] = data;
	    if (callback & (1 << addr))
		selected_dev->callback_out(selected_dev, data, addr);
	    break;

	case 1:
	{
	    struct abc_dev *dev = abc_device[abc_devsel = data & 0x3f];
	    abc_select(dev);

	    if (dev)
		dev->out_data[addr] = data;
	    break;
	}

	case 7:
	    /* XXX: broadcast reset to devices? */
	    abc_devsel = -1;
	    abc_select(NULL);
	    break;

	default:
	    break;
	}
    }

    if (what & 0x100) {
	if (selected_dev->inp_cnt--) {
	    ABC_INP0_DATA = *selected_dev->inp_buf++;
	    selected_dev->inp_data[1] &= selected_dev->status_first_inp_mask;
	    ABC_INP1_DATA = selected_dev->inp_data[1];
	    /* Callback is always false here, because we are one byte "ahead" */
	    callback = false;
	} else {
	    ABC_INP0_DATA = selected_dev->inp_data[0];
	}
	if (callback & 0x100)
	    selected_dev->callback_inp(selected_dev, 0);
    }

    if (what & 0x200) {
	ABC_INP1_DATA = selected_dev->inp_data[1];
	if (callback & 0x200)
	    selected_dev->callback_inp(selected_dev, 1);
    }

    ABC_BUSY_STATUS = what;
}

void abc_setup_out_queue(struct abc_dev *dev, void *buf, size_t len,
			 uint8_t status, uint8_t status_first_mask)
{
    mask_irq(ABC_IRQ);

    dev->status_first_out_mask = status_first_mask;
    dev->out_buf = buf;
    dev->out_cnt = len;
    ABC_INP1_DATA = dev->inp_data[1] = status;

    unmask_irq(ABC_IRQ);
}

void abc_setup_inp_queue(struct abc_dev *dev, const void *buf, size_t len,
			 uint8_t status, uint8_t status_first_mask)
{
    mask_irq(ABC_IRQ);

    dev->status_first_inp_mask = status_first_mask;
    dev->inp_buf = buf;
    dev->inp_cnt = len - 1;
    ABC_INP0_DATA = *dev->inp_buf++;
    ABC_INP1_DATA = dev->inp_data[1] = status;

    unmask_irq(ABC_IRQ);
}

void abc_register(struct abc_dev *dev, unsigned int devsel)
{
    if (devsel > 63)
	return;

    mask_irq(ABC_IRQ);

    abc_device[devsel] = dev;
    if (devsel == abc_devsel)
	abc_select(dev);

    unmask_irq(ABC_IRQ);
}

void abc_init(void)
{
    unsigned int devsel;

    mask_irq(ABC_IRQ);

    devsel = ABC_IOSEL;
    abc_devsel = (devsel & 0x100) ? -1U : devsel & 0x3f;
    abc_select(NULL);

    unmask_irq(ABC_IRQ);
}
