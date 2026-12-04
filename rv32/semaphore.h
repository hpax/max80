#ifndef MYRISCV_SEMAPHORE_H
#define MYRISCV_SEMAPHORE_H 1

/* MyRISCV semaphore interface (tiniest semaphore ever?) */

#include <macros.h>
#include <thread.h>

#include <myriscv/lrsc.h>

#if THREADS > 30
# error "struct semaphore supports max 30 threads"
#endif

struct semaphore {
    /*
     * count serves double duty:
     * if count <= 0 it is - the number of free slots for the semaphore
     * if count >= 0 it is a bitmask of waiters
     * Note that 0 has both meanings!
     */
    int32_t count;
};
typedef struct semaphore sem_t;

/* Semaphore initialization value with a given number of slots */
#define SEMAPHORE_INIT(x) { .count = -(x) }

/*
 * Nonblocking down semaphore: safe to call from machine context.
 * Returns true if the semaphore was acquired, false if not.
 */
inline bool sem_try_down(struct semaphore *sem)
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
inline ticks_t sem_down(struct semaphore *sem)
{
    /* Critical region short enough to have guaranteed progress */
    int32_t count = _lr_w(&sem->count);
    if (__likely(count < 0)) {
	_sc_w(&sem->count, count + 1); /* Does nothing if trap happened */
	return 0;
    }

    register int32_t *_waiters asm("t1") = &sem->count;
    register uint32_t _sleep asm("a0");
    asm volatile("trapeq %1, zero, zero"
		 : "=r" (_sleep)
		 : "i" (CTRAP_BLOCK_SEM), "r" (_waiters)
		 : "memory");
    return _sleep;
}

/*
 * Up (release) semaphore. Safe to use from machine mode.
 * Returns the amount of time slept, if any.
 */
ticks_t sem_up(struct semaphore *sem);

#endif /* MYRISCV_SEMAPHORE_H */
