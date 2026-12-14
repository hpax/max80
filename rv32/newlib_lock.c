/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "semaphore.h"
#include "rmutex.h"
#include <sys/lock.h>

#ifndef _RETARGETABLE_LOCKING
# error "Rebuild newlib with --enable-newlib-retargetable-locking"
#endif

struct __lock {
    union {
	sem_t sem;
	rmutex_t recursive;
    };
};

struct __lock __lock___sfp_recursive_mutex = { .recursive = RMUTEX_INIT };
struct __lock __lock___atexit_recursive_mutex = { .recursive = RMUTEX_INIT };
struct __lock __lock___malloc_recursive_mutex = { .recursive = RMUTEX_INIT };
struct __lock __lock___env_recursive_mutex = { .recursive = RMUTEX_INIT };
struct __lock __lock___at_quick_exit_mutex = { .sem = SEMAPHORE_INIT(1) };
struct __lock __lock___tz_mutex = { .sem = SEMAPHORE_INIT(1) };
struct __lock __lock___dd_hash_mutex = { .sem = SEMAPHORE_INIT(1) };
struct __lock __lock___arc4random_mutex = { .sem = SEMAPHORE_INIT(1) };

void __retarget_lock_init(_LOCK_T *lock)
{
    *lock = malloc(sizeof **lock);
    if (!*lock)
	_die();
    (*lock)->sem = SEMAPHORE_INIT(1);
}

void __retarget_lock_init_recursive(_LOCK_T *lock)
{
    *lock = malloc(sizeof **lock);
    if (!*lock)
	_die();
    (*lock)->recursive = RMUTEX_INIT;
}

void __retarget_lock_close(_LOCK_T lock)
{
    free(lock);
}

void __retarget_lock_close_recursive(_LOCK_T lock)
{
    free(lock);
}

void __retarget_lock_acquire(_LOCK_T lock)
{
    sem_down(&lock->sem);
}

void __retarget_lock_acquire_recursive(_LOCK_T lock)
{
    rmutex_get(&lock->recursive);
}

int __retarget_lock_try_acquire(_LOCK_T lock)
{
    return sem_try_down(&lock->sem);
}

int __retarget_lock_try_acquire_recursive(_LOCK_T lock)
{
    return rmutex_try_get(&lock->recursive);
}

void __retarget_lock_release(_LOCK_T lock)
{
    sem_up(&lock->sem);
}

void __retarget_lock_release_recursive(_LOCK_T lock)
{
    rmutex_put(&lock->recursive);
}
