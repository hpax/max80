/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "gdbstub.h"
#include <console.h>
#include <ctrap.h>
#include <myriscv/riscv.h>

/* Putting this in .data.early prevents it from being scrubbed on soft reset */
__data_early struct gdbstub_opts ___gdbstub_opts = {
    .xcp	= (1 << MCAUSE_HALTREQ)|(1 << MCAUSE_STEP),
    .ctrap	= 0
};

static inline void gdbstub_catch_exceptions(uint32_t xmask, uint32_t cmask)
{
    struct gdbstub_opts  * const gdbstub_opts = gdbstub_opts_ptr();
    const uint32_t dcsr_ebreak = (1 << 15) | (1 << 12);
    const uint32_t haltreq_mask = (1 << MCAUSE_HALTREQ)|(1 << MCAUSE_STEP);

    xmask &= ~haltreq_mask;
    gdbstub_opts->xcp   = xmask | haltreq_mask;
    gdbstub_opts->ctrap = cmask;
}

void gdbstub_init(void)
{
    /* Activate the gdbstub */

    /* Disable the actual interrupt, instead expect HALTREQ */
    mask_irq(TTY_IRQ + DEBUG_TTY);

    gdbstub_init_state();

    /* Interrupt on receiving data or BREAK */
    gdbstub_catch_exceptions((1 << MCAUSE_BREAK),
			     (-1U << CTRAP_FAILURE_MIN));
    gdbstub_config_io();

    /* Enable HALTREQ; allow it to persist across soft reset */
    SYS_HALTCTL = SYS_HALTCTL_EN | SYS_HALTCTL_NORESET;
}

void gdbstub_config_io(void)
{
    const uint32_t dcsr_ebreak = (1 << 15) | (1 << 12);
    uint32_t irqctl =
	(TTY_STATUS_RX_EMPTY | TTY_STATUS_RX_BREAK)
	| (TTY_STATUS_RX_EMPTY << 16);

    csrc(dcsr, dcsr_ebreak);
    TTY_IRQCTL(DEBUG_TTY) = irqctl;

    if (TTY_STATUS(DEBUG_TTY) & TTY_STATUS_DTR_IN) {
	/* gdbstub tty active */
	struct gdbstub_opts  * const gdbstub_opts = gdbstub_opts_ptr();
	const uint32_t haltreq_mask = (1 << MCAUSE_HALTREQ)|(1 << MCAUSE_STEP);
	const uint32_t xmask = gdbstub_opts->xcp & ~haltreq_mask;
	const uint32_t cmask = gdbstub_opts->ctrap;

	if (xmask | cmask)
	    csrs(dcsr, dcsr_ebreak);
    } else {
	irqctl |= TTY_STATUS_DTR_IN;
	TTY_IRQCTL(DEBUG_TTY) = irqctl;
    }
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
