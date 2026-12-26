#include "common.h"
#include "io.h"
#include "abcio.h"
#include "sys.h"
#include "console.h"
#include "config.h"
#include "thread.h"
#include "services.h"

__bss_hot notifier_t abc_notifier;

/*
 * Called in user mode. Named _main() rather than main() due to
 * nonstandard prototype.
 */
__preserve_none __hot int _main(void)
{
    unsigned int max_abc_latency = 0;
    unsigned int abc_latency;
    uint32_t last_trace = timer_count();

    while (1) {
	notifier_wait(&abc_notifier, -1, -1);

	if (unlikely(do_update_config) && update_config()) {
	    abc_init_memmap();
	    rtc_abc_config();
	    filesystem_request(FILESYSTEM_CONFIG);
	    pun80_config();
	    netserv_config();
	}

	netserv_io_poll();

	abc_latency = ABC_LATENCY;

	/* Trigger on first underrun OR a new higher latency */
	if (abc_latency > max_abc_latency ||
	    (abc_latency & 255) > (max_abc_latency & 255)) {
	    const unsigned long ns_per_2048_sdram_cycles =
		2048000000000ULL/SDRAM_CLOCK_HZ;
	    bool abc_underrun = abc_latency > 255;
	    max_abc_latency = abc_latency;
	    abc_latency &= 255;
	    con_printf("\nWorst ABC-bus latency: %u SDRAM cycles (%lu ns)",
		       abc_latency,
		       (abc_latency * ns_per_2048_sdram_cycles + 2047) >> 11);
	    if (abc_underrun)
		con_puts(": UNDERRUN!");
	    con_putc('\n');
	}

	uint32_t now = timer_count();
	if (now - last_trace >= TIMER_HZ) {
	    last_trace = now;
	    uint32_t memrd = ABC_LAST_MEMRD;
	    if ((memrd & ABC_LAST_MEMRD_VALID) && (ABC_STATUS & ABC_STATUS_LIVE)) {
		irqmask_t mask = mask_irq(ABC_IRQ);
		struct abc_dev *dev = abc_selected_dev();
		uint32_t iosel = ABC_IOSEL;
		uint32_t inp = ABC_INP;
		uint32_t busy = ABC_BUSY;
		unsigned int in_count = dev ? dev->inp_cnt : 0;
		unsigned int out_count = dev ? dev->out_cnt : 0;
		unsigned int status = dev ? dev->inp_data[1] : 0;
		set_irqs(mask);

		con_printf("\nABC: XMEMFL#=%04x IOSEL=%03x INP=%05x "
			   "busy=%08x in=%u out=%u status=%02x\n",
			   memrd & ABC_LAST_MEMRD_ADDR, iosel, inp,
			   busy, in_count, out_count, status);
	    }
	}
    }
}
