/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "common.h"
#include "io.h"
#include "abcio.h"
#include "sys.h"
#include "console.h"
#include "config.h"
#include "boardinfo_fpga.h"
#include "thread.h"

/*
 * Called in user mode. Named _main() rather than main() due to
 * nonstandard prototype.
 */
__preserve_none __hot int _main(void)
{
    unsigned int max_abc_latency = 0;
    unsigned int abc_latency;

    while (1) {
	wait_main_event();

	if (unlikely(do_write_rtc))
	    write_rtc();

	if (unlikely(do_update_boardinfo))
	    rom_update_boardinfo();

	if (unlikely(do_update_config)) {
	    update_config();
	    abc_init_memmap();
	    rtc_abc_config();
	    abcdisk_config();
	    pun80_config();
	    netserv_config();
	}

	abcdisk_io_poll();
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
