/*
 * Simple disk cache in a fixed SDRAM partition above the sbrk heap.
 */

#include "common.h"
#include "list.h"
#include "sdcard.h"
#include "sys.h"
#include "systime.h"
#include "atomic.h"
#include "console.h"
#include "rmutex.h"

/*
 * The linker reserves DISK_CACHE_SIZE bytes at the top of SDRAM.
 */
#define MAX_ARENA_SIZE		DISK_CACHE_SIZE

#define CACHE_BLOCK_BITS	5
#define CACHE_BLOCK_SHIFT	(CACHE_BLOCK_BITS+SECTOR_SHIFT)
#define CACHE_BLOCK_SECTORS	(1 << CACHE_BLOCK_BITS)
#define CACHE_BLOCK_SIZE	(SECTOR_SIZE << CACHE_BLOCK_BITS)

#define MAX_CACHE_BLOCKS	(MAX_ARENA_SIZE/CACHE_BLOCK_SIZE)
#define CACHE_HASH_SIZE		(MAX_CACHE_BLOCKS*2)

/* Minimum alignment for brk */
#define HEAP_ALIGN		32

typedef sector_t block_t;
#define NO_BLOCK ((block_t)(-1))

enum block_status {
    FL_NOTCACHE	 = 0,		/* not initialized */
    FL_CACHE_BIT = 1,
    FL_FREE      = FL_CACHE_BIT,
    FL_VALID_BIT = 2,
    FL_VALID     = FL_CACHE_BIT | FL_VALID_BIT,
    FL_CLEAN     = FL_VALID,
    FL_DIRTY_BIT = 4,
    FL_DIRTY     = FL_VALID | FL_DIRTY_BIT
};

struct cache_block {
    struct dll hash;		/* Link in hash chain */
    struct dll lru;		/* Link in LRU chain */
    block_t block;		/* Physical block index */
    enum block_status flags;	/* Status flags */
};

static unsigned int cache_dirty_blocks;

static struct dll __dram_bss cache_hash[CACHE_HASH_SIZE];
static struct cache_block __dram_bss cache_blocks[MAX_CACHE_BLOCKS];

extern char __heap_start[], __heap_end[];
extern char __disk_cache_start[], __disk_cache_end[];
#define CACHE_START	__disk_cache_start
#define CACHE_END	__disk_cache_end

/* Convert between data and metadata pointers */
static inline __constfunc char *bp_to_data(const struct cache_block *block)
{
    return CACHE_START + ((block - cache_blocks) << CACHE_BLOCK_SHIFT);
}
static inline __constfunc struct cache_block *data_to_bp(void *data)
{
    return &cache_blocks[((char *)data - CACHE_START) >> CACHE_BLOCK_SHIFT];
}

static struct dll lru_list;
/* Covers metadata and data copies as well as SD I/O and invalidation. */
static rmutex_t cache_mutex = RMUTEX_INIT;

static size_t cur_brk;

static void invalidate_all(void);

__bss_hot static struct disk_led {
    atomic_t counter;
    unsigned int timer;
} disk_led;

#define DISK_LED_DELAY_TICKS	8	/* 8 ticks @ 32 Hz = 250 ms */

/*
 * Called by the timer interrupt
 */
void disk_timer_tick(void)
{
    if (!disk_led.counter) {
	if (disk_led.timer > 0) {
	    if (--disk_led.timer == 0)
		set_led(LED_DISKIO, false);
	}
    }
}

/*
 * Enable LED
 */
static void disk_led_on(void)
{
    atomic_t lc = _lr_w((int *)&disk_led.counter);
    disk_led.timer = DISK_LED_DELAY_TICKS;
    _sc_w((int *)&disk_led.counter, lc+1);
    set_led(LED_DISKIO, true);
}

/*
 * Disable LED after timeout
 */
static void disk_led_off(void)
{
    atomic_decnz(&disk_led.counter);
}

static void disk_led_zap(void)
{
    set_led(LED_DISKIO, false);
    atomic_set(&disk_led.counter, 0);
}

static void get_mutex(void)
{
    disk_led_on();
    rmutex_get(&cache_mutex);
}

static void put_mutex(void)
{
    rmutex_put(&cache_mutex);
    disk_led_off();
}

static inline __constfunc struct dll *hash_slot(block_t block)
{
    uint64_t m;
    uint32_t hash;

    m = UINT64_C(0x34f1f85d) * block;
    hash = (m >> 32) + m;

    return &cache_hash[hash % CACHE_HASH_SIZE];
}

static struct cache_block *disk_cache_find(block_t block)
{
    struct dll *hp, *bhp;
    struct cache_block *bp;

    hp = hash_slot(block);

    for (bhp = hp->next; bhp != hp; bhp = bhp->next) {
	bp = container_of(bhp, struct cache_block, hash);
	if (bp->block == block)
	    return bp;
    }

    return NULL;
}

static void invalidate_block(struct cache_block *bp)
{
    unsigned int flags = bp->flags;
    if (flags & FL_VALID_BIT) {
	if (flags & FL_DIRTY_BIT)
	    cache_dirty_blocks--;
	dll_remove(&bp->hash);
	bp->block = NO_BLOCK;
	bp->flags = FL_FREE;
	dll_demote(&lru_list, &bp->lru);
    }
}

static DRESULT sync_block(struct cache_block *bp)
{
    if (sdc.status & (STA_NOINIT | STA_NODISK))
	goto err;

    if (bp->flags == FL_DIRTY) {
	sector_t sector = bp->block << CACHE_BLOCK_BITS;
	sector_t size = sdc.lbasize;
	sector_t sectors = min(CACHE_BLOCK_SECTORS, size - sector);

	if (sdcard_write_sectors(bp_to_data(bp), sector, sectors)
	    != (int)sectors) {
	    goto err;
	}
	if (--cache_dirty_blocks == 0)
	    disk_led_off();

	bp->flags = FL_CLEAN;
    }

    return RES_OK;

err:
    if (sdc.status & (STA_NOINIT | STA_NODISK))
	invalidate_all();
    return RES_ERROR;
}

static DRESULT clear_block(struct cache_block *bp)
{
    DRESULT rv;

    rv = sync_block(bp);
    if (rv != RES_OK)
	return rv;

    invalidate_block(bp);
    return RES_OK;
}

static DRESULT sync_all(void)
{
    struct dll *bhp;
    struct cache_block *bp;

    for (bhp = lru_list.next; cache_dirty_blocks && bhp != &lru_list;
	 bhp = bhp->next) {
	bp = container_of(bhp, struct cache_block, lru);

	if (bp->flags == FL_DIRTY) {
	    DRESULT rv = sync_block(bp);
	    if (rv != RES_OK)
		return rv;
	}
    }

    return RES_OK;
}

static void invalidate_all(void)
{
    struct cache_block *bp  = cache_blocks;
    const struct cache_block *ebp = data_to_bp(CACHE_END);

    while (bp < ebp)
	invalidate_block(bp++);

    cache_dirty_blocks = 0;
    disk_led_zap();
}

static struct cache_block *disk_cache_get(block_t block, bool do_read)
{
    const sector_t size = sdc.lbasize;
    struct cache_block *bp;

    if (sdc.status & (STA_NOINIT | STA_NODISK))
	goto err;

    bp = disk_cache_find(block);

    if (!bp) {
	/* Block not in cache, need to get it */
	sector_t sector = block << CACHE_BLOCK_BITS;
	int sectors = CACHE_BLOCK_SECTORS;

	if (sector >= size)
	    return NULL;

	if (size - sector < (sector_t)sectors)
	    sectors = size - sector; /* Truncated final block */

	/* Get the oldest block */
	bp = container_of(lru_list.prev, struct cache_block, lru);
	if (clear_block(bp) != RES_OK)
	    return NULL;

	if (do_read) {
	    if (sdcard_read_sectors(bp_to_data(bp), sector, sectors) != sectors)
		goto err;

	    bp->flags = FL_CLEAN;
	}

	bp->block = block;
	dll_insert_head(hash_slot(block), &bp->hash);
    }

    dll_promote(&lru_list, &bp->lru);
    return bp;

err:
    if (sdc.status & (STA_NOINIT | STA_NODISK))
	invalidate_all();
    return NULL;
}

/* --------------------------------------------------------------------------
 *  Heap management
 * ------------------------------------------------------------------------- */

#define ARENA_START		((size_t)&__heap_start)
#define ARENA_END		((size_t)&__heap_end)

void *_sbrk(ptrdiff_t increment)
{
    const size_t heap_start = align_up(ARENA_START, HEAP_ALIGN);
    size_t new_brk;

    /* Newlib serializes sbrk with its recursive allocator lock. */
    if (increment >= 0) {
	if ((size_t)increment > ARENA_END - cur_brk)
	    goto err;
	new_brk = align_up(cur_brk + increment, HEAP_ALIGN);
	if (new_brk > ARENA_END)
	    goto err;
    } else {
	size_t decrease = -(size_t)increment;
	new_brk = decrease > cur_brk - heap_start ?
	    heap_start : align_up(cur_brk - decrease, HEAP_ALIGN);
    }

    size_t old_brk = cur_brk;
    cur_brk = new_brk;
    return (void *)old_brk;

err:
    errno = ENOMEM;
    return (void *)(-1);
}

void heap_init(void)
{
    const size_t heap_start = align_up(ARENA_START, HEAP_ALIGN);

    cur_brk = heap_start;
    con_printf("heap_init: start %p, end %p, cache %u blocks\n",
	       (void *)cur_brk, (void *)ARENA_END,
	       (unsigned int)MAX_CACHE_BLOCKS);

    dll_init(&lru_list);

    struct dll * const hep = cache_hash + CACHE_HASH_SIZE;
    for (struct dll *hp = cache_hash; hp < hep; hp++)
	dll_init(hp);

    for (struct cache_block *bp = cache_blocks;
	 bp < cache_blocks + MAX_CACHE_BLOCKS; bp++) {
	bp->block = NO_BLOCK;
	bp->flags = FL_FREE;
	dll_init(&bp->hash);
	dll_insert_tail(&lru_list, &bp->lru);
    }
}

/* --------------------------------------------------------------------------
 *  Interface to fatfs
 * ------------------------------------------------------------------------- */

DSTATUS disk_initialize(BYTE drive)
{
    DSTATUS status;

    if (drive != 0)
	return STA_NOINIT | STA_NODISK;

    get_mutex();
    /* If we get here, STA_NOINIT was set at some point, so cache is bad */
    invalidate_all();
    status = sdc.fsstatus = sdcard_init();
    put_mutex();
    return status;
}

static DRESULT disk_ioctl_locked(BYTE command, void *buffer)
{
    if ((sdc.fsstatus | sdc.status) & STA_NOINIT)
	return RES_NOTRDY;

    if (command != CTRL_SYNC && !buffer)
	return RES_PARERR;

    switch (command) {
    case CTRL_SYNC:
	return sync_all();
    case GET_SECTOR_SIZE:
	*(WORD *)buffer = SECTOR_SIZE;
	return RES_OK;
    case GET_SECTOR_COUNT:
	*(DWORD *)buffer = sdc.lbasize;
	return RES_OK;
    case GET_BLOCK_SIZE:
	*(DWORD *)buffer = CACHE_BLOCK_SECTORS;
	return RES_OK;
    default:
	return RES_PARERR;
    }
}

static DRESULT disk_read_locked(BYTE *buffer,
			       LBA_t sectornumber, UINT sectorcount)
{
    if ((sdc.fsstatus | sdc.status) & STA_NOINIT)
	return RES_NOTRDY;

    if (!sectorcount)
	return RES_OK;

    size_t len = (size_t)sectorcount << SECTOR_SHIFT;
    if ((len >> SECTOR_SHIFT) != sectorcount ||
	!buffer || sectornumber >= sdc.lbasize ||
	sectorcount > sdc.lbasize - sectornumber)
	return RES_PARERR;

    block_t block = sectornumber >> CACHE_BLOCK_BITS;
    block_t last = (sectornumber + sectorcount - 1) >> CACHE_BLOCK_BITS;
    size_t offset = (sectornumber & (CACHE_BLOCK_SECTORS-1)) << SECTOR_SHIFT;

    while (block <= last) {
	struct cache_block *bp = disk_cache_get(block, true);
	if (!bp)
	    return RES_ERROR;

	size_t bytes = min(CACHE_BLOCK_SIZE - offset, len);

	memcpy(buffer, bp_to_data(bp) + offset, bytes);
	buffer += bytes;
	len -= bytes;
	block++;
	offset = 0;
    }

    return RES_OK;
}

static DRESULT disk_write_locked(const BYTE *buffer, LBA_t sectornumber,
				UINT sectorcount)
{
    if ((sdc.fsstatus | sdc.status) & STA_NOINIT)
	return RES_NOTRDY;

    if (!sectorcount)
	return RES_OK;

    size_t len = (size_t)sectorcount << SECTOR_SHIFT;
    if ((len >> SECTOR_SHIFT) != sectorcount ||
	!buffer || sectornumber >= sdc.lbasize ||
	sectorcount > sdc.lbasize - sectornumber)
	return RES_PARERR;
    if (sdc.status & STA_PROTECT)
	return RES_WRPRT;

    block_t block = sectornumber >> CACHE_BLOCK_BITS;
    block_t last = (sectornumber + sectorcount - 1) >> CACHE_BLOCK_BITS;
    size_t offset = (sectornumber & (CACHE_BLOCK_SECTORS-1)) << SECTOR_SHIFT;
    size_t size = sdc.lbasize;

    while (block <= last) {
	sector_t sector = block << CACHE_BLOCK_BITS;
	sector_t sectors = min(CACHE_BLOCK_SECTORS, size - sector);
	size_t block_bytes = sectors << SECTOR_SHIFT;
	size_t bytes = min(block_bytes - offset, len);
	struct cache_block *bp;

	bp = disk_cache_get(block, bytes < block_bytes);
	if (!bp)
	    return RES_ERROR;

	if (!(bp->flags & FL_DIRTY_BIT)) {
	    bp->flags = FL_DIRTY;
	    if (!cache_dirty_blocks++)
		disk_led_on();
	}

	memcpy(bp_to_data(bp) + offset, buffer, bytes);
	buffer += bytes;
	len -= bytes;
	block++;
	offset = 0;
    }

    return RES_OK;
}

DRESULT disk_ioctl(BYTE drive, BYTE command, void *buffer)
{
    if (drive != 0)
	return RES_PARERR;
    get_mutex();
    DRESULT rv = disk_ioctl_locked(command, buffer);
    put_mutex();
    return rv;
}

DRESULT disk_read(BYTE drive, BYTE *buffer, LBA_t sector, UINT count)
{
    if (drive != 0)
	return RES_PARERR;
    get_mutex();
    DRESULT rv = disk_read_locked(buffer, sector, count);
    put_mutex();
    return rv;
}

DRESULT disk_write(BYTE drive, const BYTE *buffer, LBA_t sector, UINT count)
{
    if (drive != 0)
	return RES_PARERR;
    get_mutex();
    DRESULT rv = disk_write_locked(buffer, sector, count);
    put_mutex();
    return rv;
}
