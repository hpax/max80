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
    }
}
