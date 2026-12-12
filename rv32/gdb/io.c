#include "gdbstub.h"

#define GDB_TTY	2

void gdbstub_init(void)
{
    TTY_STATUS(GDB_TTY) = TTY_STATUS_RX_EMPTY | TTY_STATUS_TX_EMPTY;
    TTY_IRQCTL(GDB_TTY) = 0;

    /* Enable haltreq */
    SYS_HALTACK = 1;
}

int gdbstub_read(void *data, size_t size)
{
    /* We should block until at least one byte is read */
    while (1) {
	uint16_t status = TTY_STATUS(GDB_TTY);
	if (unlikely(!(status & TTY_STATUS_USB_CONFIG)))
	    return 0;
	if (!(status & TTY_STATUS_RX_EMPTY))
	    break;
    }

    uint8_t *p  = data;
    uint8_t *ep = p + size;
    while (p < ep) {
	*p++ = TTY_DATA(GDB_TTY);
	if (TTY_STATUS(GDB_TTY) & TTY_STATUS_RX_EMPTY)
	    break;
    }

    return p - (uint8_t *)data;
}

int gdbstub_write(const void *data, size_t size)
{
    while (1) {
	uint16_t status = TTY_STATUS(GDB_TTY);
	if (unlikely(!(status & TTY_STATUS_USB_CONFIG)))
	    return 0;
	if (!(status & TTY_STATUS_TX_FULL))
	    break;
    }

    const uint8_t *p  = data;
    const uint8_t *ep = p + size;
    while (p < ep) {
	TTY_DATA(GDB_TTY) = *p++;
	if ((TTY_STATUS(GDB_TTY) &
	     (TTY_STATUS_USB_CONFIG | TTY_STATUS_TX_FULL))
	    != TTY_STATUS_USB_CONFIG)
	    break;
    }

    return p - (const uint8_t *)data;
}
