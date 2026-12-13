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

#define UNROLL_BITS	2
#define UNROLL		(1 << UNROLL_BITS)
#define STEP		(CBO_BLK << UNROLL_BITS)

begin_func sync_code, hot, global
	li	a2, SDRAM_ADDR
	bgeu	a0, a2, 2f	/* DRAM, need to actually flush */
1:
	fence.i
	ret
2:
	add	a2, a0, a1
	and	a0, a0, ~(STEP-1)

	li	a3, DCACHE_SIZE
	bgt	a1, a3, 4f
3:
	.L_n = 0
.rept UNROLL
	pa.cbo.clean .L_n (a0)
	.L_n = .L_n + CBO_BLK
.endr
	add	a0, a0, STEP
	bltu	a0, a2, 2b
	j	3b


	// The region is larger than the size of the dcache,
	// so flush the whole dcache instead
4:
	li	a0, DCACHE_CAR_ADDR	/* = CAR (geographic) addressing */
	li	a1, DCACHE_SIZE		/* Flush the entire cache */
	j	3b
end_func sync_code
