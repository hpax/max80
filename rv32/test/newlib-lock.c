/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <riscv.h>
#undef noreturn
#include "test.h"
#undef CTX_DEBUG
#include "semaphore.h"
#include "rmutex.h"
#include <sys/lock.h>
#include <stdio.h>
#include <sys/stat.h>

#ifndef _RETARGETABLE_LOCKING
# error "This test requires retargetable newlib locks"
#endif

static _LOCK_T plain, recursive;
static volatile unsigned int stage;
static char heap[32768] __attribute__((aligned(16)));
static char *heap_brk;

__LOCK_INIT(static, __at_quick_exit_mutex);
__LOCK_INIT(static, __tz_mutex);
__LOCK_INIT(static, __dd_hash_mutex);
__LOCK_INIT(static, __arc4random_mutex);
__LOCK_INIT_RECURSIVE(static, __sfp_recursive_mutex);
__LOCK_INIT_RECURSIVE(static, __atexit_recursive_mutex);
__LOCK_INIT_RECURSIVE(static, __malloc_recursive_mutex);
__LOCK_INIT_RECURSIVE(static, __env_recursive_mutex);

static IRQHANDLER_DEF(failed)
{
    stop(TEST_FAIL);
}

IRQHANDLER_DECL(ctrap,0);
IRQHANDLER_DECL(ctrap,1);
IRQHANDLER_DECL(ctrap,2);
IRQHANDLER_DECL(ctrap,3);
IRQHANDLER_DECL(ctrap,4);

irqhandler_t __trap_handler_table[64] = {
    [0 ... 63] = failed
};

__early __preserve_none unsigned int early_init(void)
{
    memset(__dram_bss_start, 0, __dram_bss_end - __dram_bss_start);
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_YIELD] = irqhandler_ctrap_1;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_SEM] = irqhandler_ctrap_2;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_RMUTEX] = irqhandler_ctrap_3;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_SCHEDULE] = irqhandler_ctrap_0;
    __trap_handler_table[MCAUSE_CTRAP + CTRAP_BLOCK_NOTIFIER] = irqhandler_ctrap_4;
    return MAIN_THREAD;
}

static __preserve_none void waiter(void *arg __unused)
{
    if (__lock_try_acquire(plain) || __lock_try_acquire_recursive(recursive))
	stop(TEST_FAIL);
    stage = 1;
    __lock_acquire(plain);
    stage = 2;
    __lock_acquire_recursive(recursive);
    stage = 3;
    __lock_release_recursive(recursive);
    __lock_release(plain);
}

static void try_down_abi(sem_t *sem, unsigned int expected)
{
    register uintptr_t result asm("a0") = (uintptr_t)sem;
    register uint32_t preserved asm("a1") = 0x13579bdf;

    asm volatile("call sem_try_down"
		 : "+r" (result), "+r" (preserved)
		 :
		 : "ra", "t0", "t1", "t2", "t3", "memory");
    if (result != expected || preserved != 0x13579bdf)
	stop(TEST_FAIL);
}

__early __preserve_none void init(void)
{
    heap_brk = heap;
    stage = 0;
    sem_t abi_sem = SEMAPHORE_INIT(1);
    try_down_abi(&abi_sem, 1);
    try_down_abi(&abi_sem, 0);
    _LOCK_T ordinary[] = {
	__at_quick_exit_mutex, __tz_mutex, __dd_hash_mutex, __arc4random_mutex
    };
    _LOCK_T nested[] = {
	__sfp_recursive_mutex, __atexit_recursive_mutex,
	__malloc_recursive_mutex, __env_recursive_mutex
    };
    for (size_t i = 0; i < ARRAY_SIZE(ordinary); i++) {
	if (!__lock_try_acquire(ordinary[i]) || __lock_try_acquire(ordinary[i]))
	    stop(TEST_FAIL);
	__lock_release(ordinary[i]);
    }
    for (size_t i = 0; i < ARRAY_SIZE(nested); i++) {
	if (!__lock_try_acquire_recursive(nested[i]) ||
	    !__lock_try_acquire_recursive(nested[i]))
	    stop(TEST_FAIL);
	__lock_release_recursive(nested[i]);
	__lock_release_recursive(nested[i]);
    }
    __lock_acquire_recursive(__malloc_recursive_mutex);
    __lock_init(plain);
    __lock_release_recursive(__malloc_recursive_mutex);
    __lock_init_recursive(recursive);
    if (!__lock_try_acquire(plain) || __lock_try_acquire(plain))
	stop(TEST_FAIL);
    __lock_acquire_recursive(recursive);
    if (!__lock_try_acquire_recursive(recursive))
	stop(TEST_FAIL);

    launch_thread(MAIN_THREAD - 1, waiter, NULL);
    if (stage != 1 ||
	thread_tcb(MAIN_THREAD - 1)->blocker_type != _BLOCK_SEMAPHORE)
	stop(TEST_FAIL);
    __lock_release(plain);
    if (stage != 2 ||
	thread_tcb(MAIN_THREAD - 1)->blocker_type != _BLOCK_MUTEX)
	stop(TEST_FAIL);
    __lock_release_recursive(recursive);
    if (stage != 2)
	stop(TEST_FAIL);
    __lock_release_recursive(recursive);
    if (stage != 3 || !__lock_try_acquire(plain))
	stop(TEST_FAIL);
    __lock_release(plain);
    __lock_close(plain);
    __lock_close_recursive(recursive);

    char buffer[16];
    FILE *fp = fmemopen(buffer, sizeof buffer, "w+");
    if (!fp)
	stop(TEST_FAIL);
    __lock_acquire_recursive(fp->_lock);
    __lock_acquire_recursive(fp->_lock);
    if (fputc('x', fp) != 'x' || fflush(fp) || buffer[0] != 'x')
	stop(TEST_FAIL);
    __lock_release_recursive(fp->_lock);
    __lock_release_recursive(fp->_lock);
    if (fclose(fp))
	stop(TEST_FAIL);
    stop(TEST_PASS);
}

void *_sbrk(ptrdiff_t incr)
{
    char *old = heap_brk;
    if (incr < 0 || (size_t)incr > (size_t)(heap + sizeof heap - old))
	return (void *)-1;
    heap_brk += incr;
    return old;
}

int _write(int fd __unused, const void *buf __unused, size_t count)
{
    return count;
}

int _read(int fd __unused, void *buf __unused, size_t count __unused)
{
    return 0;
}

int _close(int fd __unused)
{
    return 0;
}

off_t _lseek(int fd __unused, off_t offset __unused, int whence __unused)
{
    return 0;
}

int _fstat(int fd __unused, struct stat *st)
{
    st->st_mode = S_IFCHR;
    return 0;
}

int _isatty(int fd __unused)
{
    return 1;
}

__preserve_none int _main(void)
{
    stop(TEST_FAIL);
}

__early void exit(int status __unused)
{
    stop(TEST_FAIL);
}

__early void __debug(void)
{
    stop(TEST_FAIL);
}

void _die(void)
{
    stop(TEST_FAIL);
}

void abort(void)
{
    stop(TEST_FAIL);
}
