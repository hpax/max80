#include "common.h"
#include "fatfs.h"
#include "notifier.h"
#include "thread.h"
#include "timer.h"
#include "irq.h"
#include "ioregs.h"

struct fatfs_mutex {
    unsigned int owner;
    unsigned int count;
    uint32_t waiters;
};

static struct fatfs_mutex mutexes[FF_VOLUMES + 1];
static notifier_t wake[MAX_THREAD + 1];

#define MUTEX_GRANTED 1
#define MUTEX_TIMEOUT 2

/*
 * Static mutexes survive remounts. fatfs_mount holds the volume lock while
 * FatFs deletes/recreates it, and recursive acquisition covers the forced
 * mount inside f_mount.
 */
int ff_mutex_create(int vol)
{
    return vol >= 0 && vol <= FF_VOLUMES;
}

void ff_mutex_delete(int vol __unused)
{
}

static bool mutex_timeout(struct timer_data *tmr)
{
    notifier_send(tmr->pvt, MUTEX_TIMEOUT);
    return false;
}

int ff_mutex_take(int vol)
{
    unsigned int thread = this_thread();
    struct fatfs_mutex *mtx = &mutexes[vol];
    uint32_t bit = 1U << thread;
    irqmask_t mask = disable_irqs();

    if (!mtx->owner || mtx->owner == thread) {
	mtx->owner = thread;
	mtx->count++;
	set_irqs(mask);
	return 1;
    }

    wake[thread].events = 0;
    mtx->waiters |= bit;
    set_irqs(mask);

    struct timer_data timer = {
	.when = timer_now() + (uint64_t)FF_FS_TIMEOUT * TIMER_HZ / 1000,
	.what = mutex_timeout,
	.pvt = &wake[thread]
    };
    add_timer(&timer);
    int acquired;
    do {
	uint32_t events = notifier_wait(&wake[thread],
				       MUTEX_GRANTED | MUTEX_TIMEOUT,
				       MUTEX_GRANTED | MUTEX_TIMEOUT);
	mask = disable_irqs();
	/* A handoff racing the timeout must still have an owner to release it. */
	acquired = mtx->owner == thread;
	if (acquired || (events & MUTEX_TIMEOUT)) {
	    mtx->waiters &= ~bit;
	    set_irqs(mask);
	    break;
	}
	/* A delayed grant notification from a previous wait is harmless. */
	set_irqs(mask);
    } while (true);
    delete_timer(&timer);
    return acquired;
}

void ff_mutex_give(int vol)
{
    struct fatfs_mutex *mtx = &mutexes[vol];
    unsigned int next = 0;
    irqmask_t mask = disable_irqs();

    if (!--mtx->count) {
	if (mtx->waiters) {
	    next = __builtin_ctz(mtx->waiters);
	    mtx->waiters &= ~(1U << next);
	    mtx->owner = next;
	    mtx->count = 1;
	} else {
	    mtx->owner = 0;
	}
    }
    set_irqs(mask);
    if (next)
	notifier_send(&wake[next], MUTEX_GRANTED);
}

FRESULT fatfs_mount(FATFS *fs, const TCHAR *path, BYTE opt)
{
    /* MAX80 currently has exactly one logical volume. */
    if (!ff_mutex_take(0))
	return FR_TIMEOUT;
    FRESULT rv = f_mount(fs, path, opt);
    ff_mutex_give(0);
    return rv;
}
