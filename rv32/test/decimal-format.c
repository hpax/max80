#include <riscv.h>
#undef noreturn
#include "test.h"
#undef CTX_DEBUG
#include "common.h"
#include "thread.h"
#include <stdio.h>
#include <string.h>

static IRQHANDLER_DEF(failed) { stop(TEST_FAIL); }
irqhandler_t __trap_handler_table[64] = { [0 ... 63] = failed };

__early __preserve_none unsigned int early_init(void)
{
    memset(__dram_bss_start, 0, __dram_bss_end - __dram_bss_start);
    return MAIN_THREAD;
}

__early __preserve_none void init(void)
{
    char buf[64];
    for (unsigned int i = 0; i < 10; i++) {
	if (snprintf(buf, sizeof buf, "%u", i) != 1 ||
	    buf[0] != (char)('0' + i) || buf[1])
	    stop(TEST_FAIL);
    }
    if (snprintf(buf, sizeof buf, "%u.%u rework %02x fpga %u",
		 2U, 0U, 1U, 2U) != 20 ||
	strcmp(buf, "2.0 rework 01 fpga 2"))
	stop(TEST_FAIL);
    if (snprintf(buf, sizeof buf, "%u %u %u", 10U, 1234U, 100000000U) != 17 ||
	strcmp(buf, "10 1234 100000000"))
	stop(TEST_FAIL);
    if (snprintf(buf, sizeof buf, "%llu %llu",
		 100000001ULL, 10000000000000000ULL) != 27 ||
	strcmp(buf, "100000001 10000000000000000"))
	stop(TEST_FAIL);
    stop(TEST_PASS);
}

__preserve_none int _main(void) { stop(TEST_FAIL); }
__early void exit(int status __unused) { stop(TEST_FAIL); }
__early void __debug(void) { stop(TEST_FAIL); }
void *_sbrk(ptrdiff_t increment __unused) { stop(TEST_FAIL); }
