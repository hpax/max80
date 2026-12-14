#ifndef _MUTEX_H

#include "common.h"
#include <sys.h>
#include <thread.h>

#include <myriscv/time.h>
#include <myriscv/lrsc.h>

#if MAX_THREAD > 31
# error "struct rmutex requires MAX_THREAD <= 31"
#endif

/*
 * A recursive mutex: a mutex that can be recursively taken by the
 * owning thread.
 */
typedef struct rmutex {
    union {
	int32_t owner_count;
	struct {
	    unsigned int owner   : 5;
	    unsigned int count   : 32-5; /* Times taken - 1 */
	};
    };
    uint32_t waiters;
} rmutex_t;

#define RMUTEX_INIT ((rmutex_t){ .owner_count = 0, .waiters = 0 })

/*
 * Try to acquire the mutex. Safe to call from machine context.
 * Returns true if the mutex was acquired, otherwise false.
 */
__preserve_most bool rmutex_try_get(rmutex_t *mtx);

/*
 * Blocking get mutex: NOT safe from machine context!!!!!
 * Returns the amount of time slept, if any.
 */
__preserve_most ticks_t rmutex_get(rmutex_t *mtx);

/*
 * Release mutex. Safe to use from machine context.
 * Returns the amount of time slept, if any.
 */
__preserve_most ticks_t rmutex_put(rmutex_t *mtx);

#endif /* _MUTEX_H */
