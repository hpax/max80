#include "common.h"
#include "fatfs.h"
#include "notifier.h"
#include "thread.h"
#include "timer.h"
#include "irq.h"
#include "ioregs.h"

/*
 * Private timed recursive mutexes for FatFs: one per volume, plus the
 * shared system mutex at index FF_VOLUMES. These are not rmutex_t objects.
 *
 * The owner can acquire recursively; each successful take requires one
 * give. Final release hands ownership directly to the lowest-numbered
 * waiter before notifying it, preventing barging. Waiters are therefore
 * priority-ordered, not FIFO; there is no priority inheritance or guarantee
 * against starvation of lower-priority threads.
 *
 * Take returns 1 on acquisition and 0 on timeout. Only contended acquisition
 * starts a timer, using FF_FS_TIMEOUT milliseconds. Expiry notifies the
 * waiter but does not remove it from the queue. Ownership wins if a handoff
 * occurs before the waiter processes the timeout and withdraws, even if the
 * timer has already expired: this is not a strict acquisition deadline.
 * Delayed grant notifications from earlier waits do not grant ownership.
 *
 * Each thread has one reusable notifier and can have only one outstanding
 * mutex wait. Interrupts are masked briefly for state changes, not while
 * blocking. The hooks require user-thread context and valid mutex indices.
 * Give assumes a balanced release by the owner; it does not check misuse.
 *
 * Mutex storage is static and survives FatFs delete/create calls. Recursive
 * ownership lets fatfs_mount hold the volume lock across f_mount, including
 * its forced-mount acquisition of the same lock.
 *
 * Debugging: the scheduler records a notifier blocker whose object points
 * to wake[thread].waiters, not to the fatfs_mutex. Future promotion to a
 * first-class timed mutex with explicit blocker metadata would let LLVM/
 * LLDB's $blocker identify the mutex, owner, recursion count and deadline
 * instead of exposing only the notification mechanism.
 */
struct fatfs_mutex {
    unsigned int owner;		/* Thread ID; zero means unlocked */
    unsigned int count;		/* Number of outstanding acquisitions */
    uint32_t waiters;		/* Bitmask indexed by thread ID */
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
