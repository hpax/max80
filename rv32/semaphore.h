#ifndef _SEMAPHORE_H
#define _SEMAPHORE_H 1

/*
 * MyRISCV semaphore interface (tiniest semaphore ever?)
 * This is a non-recursive counting semaphore.
 */

#include <common.h>
#include <sys.h>
#include <thread.h>
#include <riscv.h>

#if MAX_THREAD > 30
# error "struct semaphore requires MAX_THREAD <= 30"
#endif

typedef struct semaphore {
    /*
     * count serves double duty:
     * if count <= 0 it is - the number of free slots for the semaphore
     * if count >= 0 it is a bitmask of waiters
     * Note that 0 has both meanings!
     */
    int32_t count;
} sem_t;

/* Semaphore initialization value with a given number of open slots */
#define SEMAPHORE_INIT(x) ((sem_t){ .count = -(x) })

/*
 * Nonblocking down semaphore: safe to call from machine context.
 * Returns true if the semaphore was acquired, false if not.
 */
__preserve_most inline bool sem_try_down(sem_t *sem)
{
    bool ok;
    /* Critical region short enough to have guaranteed progress */
    int32_t count = _lr_w(&sem->count);
    ok = __likely(count < 0);
    count += ok;
    _sc_w(&sem->count, count);
    return ok;
}

/*
 * Blocking down semaphore: NOT safe from machine context!!!!!
 * Returns the amount of time slept, if any.
 */
__preserve_most ticks_t sem_down(sem_t *sem);

/*
 * Up (release) semaphore. Safe to use from machine mode.
 * Returns the amount of time slept, if any.
 */
__preserve_most ticks_t sem_up(sem_t *sem);

#endif /* _SEMAPHORE_H */
