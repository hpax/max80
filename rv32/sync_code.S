//
// sync_code.S: sync a memory area after code modification from the CPU
//
// Note: code syncing is not required after code modification by DMA,
// but fence.i *is* still required.
//
// void sync_code(const volatile void *ptr, size_t len);
//

#include <asm.h>
#include <iodevs.h>
#include <sys.h>

#define CBO_BITS	2
#define UNROLL_BITS	2

#define CBO_BLK	(1 << CBO_BITS)
#define UNROLL	(1 << UNROLL_BITS)
#define STEP	(CBO_BLK*UNROLL)

begin_func sync_code, hot, global
	li	a2, SDRAM_ADDR
	bgeu	a0, a2, 2f	// DRAM, need to actually flush
1:
	fence.i
	ret
2:
	add	a2, a0, a1
	and	a0, a0, ~(STEP-1)

	li	a3, DCACHE_SIZE
	bgt	a1, a3, 4f
3:
	pa.cbo.clean 0*CBO_BLK (a0)
	pa.cbo.clean 1*CBO_BLK (a0)
	pa.cbo.clean 2*CBO_BLK (a0)
	pa.cbo.clean 3*CBO_BLK (a0)
	add	a0, a0, STEP
	bltu	a0, a2, 2b
	j	3b


	// The region is larger than the size of the dcache,
	// so flush the whole dcache instead
4:
	li	a0, SDRAM_END		// = CAR (physical) addressing
	li	a1, DCACHE_SIZE		// Flush the entire cache
	j	3b
end sync_code
