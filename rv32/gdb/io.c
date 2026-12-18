/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "gdbstub.h"
#include <console.h>
#include <ctrap.h>
#include <myriscv/riscv.h>

void gdbstub_init(void)
{
    /* Activate the gdbstub */

    /* Disable the actual interrupt, instead expect HALTREQ */
    mask_irq(TTY_IRQ + DEBUG_TTY);

    gdbstub_init_state();

    /* Interrupt on receiving data or BREAK */
    TTY_IRQCTL(DEBUG_TTY) =
	(TTY_STATUS_RX_EMPTY | TTY_STATUS_RX_BREAK)
	| (TTY_STATUS_RX_EMPTY << 16);

    gdbstub_catch_exceptions((1 << MCAUSE_HALTREQ) |
			     (1 << MCAUSE_STEP) |
			     (1 << MCAUSE_BREAK),
			     (-1U << CTRAP_FAILURE_MIN));

    /* Enable HALTREQ; allow it to persist across soft reset */
    SYS_HALTCTL = SYS_HALTCTL_EN | SYS_HALTCTL_NORESET;
    con_puts("gdbstub started\n");
}

int gdbstub_read_byte(void)
{
    while (1) {
	unsigned int status = TTY_STATUS(DEBUG_TTY);

	if (likely(!(status & TTY_STATUS_RX_EMPTY)))
	    return TTY_DATA(DEBUG_TTY);
	if (unlikely(status & TTY_STATUS_RX_BREAK)) {
	    /*
	     * Clear pending BREAK. This really, really should reset
	     * the gdbstub to its idle state.
	     */
	    TTY_STATUS(DEBUG_TTY) = TTY_STATUS_RX_BREAK; /* Clear BREAK */
	    return 0x03;
	} else if (0 && unlikely(!(status & TTY_STATUS_USB_CONFIG))) {
	    /* Use DTR instead? */
	    return -1;
	}

	waitfor(TTY_IRQ+DEBUG_TTY);
    }
}

int gdbstub_write(const void *data, size_t size)
{
    const uint8_t *p  = data;
    const uint8_t *ep = p + size;
    while (p < ep) {
	unsigned int status = TTY_STATUS(DEBUG_TTY);
	if (0 && unlikely(!(status & TTY_STATUS_USB_CONFIG)))
	    return -1;
	if (likely(!(status & TTY_STATUS_TX_FULL)))
	    TTY_DATA(DEBUG_TTY) = *p++;
    }
    return 0;
}
