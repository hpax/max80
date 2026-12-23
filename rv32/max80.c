/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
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
	if (abc_latency > max_abc_latency) {
	    max_abc_latency = abc_latency;
	    con_printf("\nWorst ABC-bus latency: %u SDRAM cycles%s\n",
		       abc_latency & 255,
		       (abc_latency >> 8) ? " UNDERRUN" : "");
	}
    }
}
