#include "gdbstub.h"
#include <console.h>
#include <ctrap.h>
#include <myriscv/riscv.h>

void gdbstub_start(void)
{
    /* Activate the gdbstub */
    mask_irq(TTY_IRQ + GDB_TTY);

    TTY_IRQCTL(GDB_TTY) = (TTY_STATUS_RX_EMPTY | TTY_STATUS_USB_CONFIG)
	| ((TTY_STATUS_RX_EMPTY | TTY_STATUS_USB_CONFIG) << 16);

    gdbstub_catch_exceptions((1 << MCAUSE_HALTREQ) |
			     (1 << MCAUSE_STEP) |
			     (1 << MCAUSE_BREAK),
			     (-1U << CTRAP_FAILURE_MIN));

    /* Set as initialized */
    gdbstub_opts_ptr()->init = true;

    con_puts("gdbstub started\n");
}

void irqhandler_tty_2(void)
{
    if (TTY_IRQCTL(GDB_TTY) & (TTY_STATUS_DTR_IN | TTY_STATUS_RX_BREAK))
	gdbstub_start();
}

void gdbstub_init(void)
{
    TTY_STATUS(GDB_TTY) = TTY_STATUS_RX_EMPTY | TTY_STATUS_TX_EMPTY;

    gdbstub_opts_ptr()->init = false;
    gdbstub_catch_exceptions(0, 0);

    /* Enable haltreq */
    SYS_HALTREQ = 1;

    /* Enable the gdbstub if/when DTR gets asserted */
    if (1 || (TTY_STATUS(GDB_TTY) & (TTY_STATUS_DTR_IN|TTY_STATUS_RX_BREAK))) {
	gdbstub_start();
    } else {
	TTY_IRQCTL(GDB_TTY) = TTY_STATUS_DTR_IN | TTY_STATUS_RX_BREAK;
	gdbstub_catch_exceptions(0, 0);
	unmask_irq(TTY_IRQ + GDB_TTY);
	con_puts("gdbstub waiting for connect\n");
    }
}

int gdbstub_read_byte(void)
{
    while (1) {
	unsigned int status = TTY_STATUS(GDB_TTY);

	if (likely(!(status & TTY_STATUS_RX_EMPTY)))
	    return TTY_DATA(GDB_TTY);
	if (unlikely(!(status & TTY_STATUS_USB_CONFIG)))
	    return -1;

	waitfor(TTY_IRQ+GDB_TTY);
    }
}

int gdbstub_write(const void *data, size_t size)
{
    const uint8_t *p  = data;
    const uint8_t *ep = p + size;
    while (p < ep) {
	unsigned int status = TTY_STATUS(GDB_TTY);
	if (unlikely(!(status & TTY_STATUS_USB_CONFIG)))
	    return -1;
	if (likely(!(status & TTY_STATUS_TX_FULL)))
	    TTY_DATA(GDB_TTY) = *p++;
    }
    return 0;
}
