#ifndef _MUTEX_H

#include <macros.h>
#include <thread.h>

#include <myriscv/lrsc.h>

/*
 * A recursive mutex: a mutex that can be recursively taken by the
 * owning thread.
 */
struct mutex {
    int32_t owner_count;
    int32_t waiters;
};
typedef struct mutex mutex_t;

#define MUTEX_INIT { .owner_count = 0, .waiters = 0 }

/*
 * Try to acquire the mutex. Safe to call from machine context.
 * Returns true if the mutex was acquired, otherwise false.
 */
bool mutex_try_get(struct mutex *mtx);

/*
 * Blocking get mutex: NOT safe from machine context!!!!!
 * Returns the amount of time slept, if any.
 */
ticks_t mutex_get(struct mutex *mtx);

/*
 * Release mutex. Safe to use from machine context.
 * Returns the amount of time slept, if any.
 */
ticks_t mutex_put(struct mutex *mtx);

#endif /* _MUTEX_H */
