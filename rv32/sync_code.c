#include <common.h>
#include <sys.h>

void sync_code(const void *region, size_t len)
{
    const size_t unroll = 4;
    uintptr_t base = (uintptr_t)region;

    if (unlikely(base >= SDRAM_ADDR)) {
	if (unlikely(len > DCACHE_SIZE)) {
	    /* More than the size of the dcache; flush the whole thing */
	    base = DCACHE_CAR_ADDR;
	    len  = DCACHE_SIZE;
	}
	const uintptr_t end = base + len;
	base &= ~((unroll * 4) - 1);

	while (base < end) {
	    uint32_t * const p = (uint32_t *)base;
#pragma clang loop unroll(full)
	    for (size_t i = 0; i < unroll; i++)
		cbo_clean(p+i);

	    base += 4*unroll;
	}
    }

    fence_i();
}
