#include "gdbstub.h"
#include "console.h"

#define GDB_TTY	2

void gdbstub_init(void)
{
    TTY_STATUS(GDB_TTY) = TTY_STATUS_RX_EMPTY | TTY_STATUS_TX_EMPTY;
    TTY_IRQCTL(GDB_TTY) = (TTY_STATUS_RX_EMPTY | TTY_STATUS_USB_CONFIG)
	| ((TTY_STATUS_RX_EMPTY | TTY_STATUS_USB_CONFIG) << 16);

    /* Enable haltreq */
    SYS_HALTREQ = 1;

    con_puts("gdbstub initialized\n");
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
