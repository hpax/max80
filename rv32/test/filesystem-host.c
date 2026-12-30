#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "ff.h"
#include "diskio.h"

#define __dram_bss
#define __constfunc
#define __unused __attribute__((unused))
#define unlikely(x) __builtin_expect(!!(x), 0)
#define min(a,b) ({ __typeof__((a)*(b)) _a = (a), _b = (b); \
		   _a < _b ? _a : _b; })
#define align_up(x,a) (((x) + (a) - 1) & ~((a) - 1))
#define container_of(p,c,m) ((c *)((char *)(p) - offsetof(c,m)))
#define SECTOR_SHIFT 9
#define SECTOR_SIZE 512U
#define DISK_CACHE_SIZE 32768U
#define MAX_THREAD 7
#define TIMER_HZ 1000
#define con_printf(...) ((void)0)
typedef uint32_t sector_t;
typedef pthread_mutex_t rmutex_t;
#define RMUTEX_INIT PTHREAD_MUTEX_INITIALIZER
static pthread_mutex_t io = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t io_changed = PTHREAD_COND_INITIALIZER;
static unsigned int cache_waiters;
static void rmutex_get(rmutex_t *m)
{
    int rv = pthread_mutex_trylock(m);
    if (rv == EBUSY) {
	pthread_mutex_lock(&io);
	cache_waiters++;
	pthread_cond_broadcast(&io_changed);
	pthread_mutex_unlock(&io);
	rv = pthread_mutex_lock(m);
    }
    assert(!rv);
}
static void rmutex_put(rmutex_t *m) { assert(!pthread_mutex_unlock(m)); }
static struct { DSTATUS status, fsstatus; unsigned long lbasize; } sdc;

char __heap_start[98304] __attribute__((aligned(16384)));
asm(".globl __heap_end, __disk_cache_start, __disk_cache_end\n"
    ".set __heap_end, __heap_start + 65536\n"
    ".set __disk_cache_start, __heap_start + 65536\n"
    ".set __disk_cache_end, __heap_start + 98304\n");

static BYTE media[8192 * SECTOR_SIZE];
static bool fail_write;
static unsigned int read_calls;
static bool pause_read, read_entered, resume_read;
static unsigned int active_io, max_io;

static int sdcard_read_sectors(void *buf, sector_t sector, int count)
{
    assert(count > 0 && sector + count <= sdc.lbasize);
    pthread_mutex_lock(&io);
    read_calls++;
    if (++active_io > max_io)
	max_io = active_io;
    if (pause_read) {
	pause_read = false;
	read_entered = true;
	pthread_cond_broadcast(&io_changed);
	while (!resume_read)
	    pthread_cond_wait(&io_changed, &io);
    }
    pthread_mutex_unlock(&io);
    memcpy(buf, media + sector * SECTOR_SIZE, count * SECTOR_SIZE);
    pthread_mutex_lock(&io);
    active_io--;
    pthread_mutex_unlock(&io);
    return count;
}

static int sdcard_write_sectors(const void *buf, sector_t sector, int count)
{
    assert(count > 0 && sector + count <= sdc.lbasize);
    if (fail_write)
	return 0;
    memcpy(media + sector * SECTOR_SIZE, buf, count * SECTOR_SIZE);
    return count;
}

static DSTATUS sdcard_init(void) { return sdc.status = 0; }
DSTATUS disk_status(BYTE drive)
{
    return drive ? STA_NOINIT | STA_NODISK : sdc.status | sdc.fsstatus;
}

#define key_t cache_key_t
/* LIST_IMPLEMENTATION */
#undef key_t
/* CACHE_IMPLEMENTATION */

typedef unsigned int irqmask_t;
typedef struct { uint32_t events, waiters, need; } notifier_t;
struct timer_data {
    uint64_t when;
    struct timer_data *next;
    bool (*what)(struct timer_data *);
    void *pvt;
};
static _Thread_local unsigned int context = 4;
static pthread_mutex_t critical = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static struct timer_data *pending[MAX_THREAD + 1];
static unsigned int waits[MAX_THREAD + 1];
static bool timer_stop;
static unsigned int this_thread(void) { return context; }
static irqmask_t disable_irqs(void)
{
    pthread_mutex_lock(&critical);
    return 1;
}
static void set_irqs(irqmask_t mask)
{
    assert(mask == 1);
    pthread_mutex_unlock(&critical);
}
static uint64_t timer_now(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}
static void add_timer(struct timer_data *t)
{
    disable_irqs();
    assert(!pending[context]);
    pending[context] = t;
    pthread_cond_broadcast(&changed);
    set_irqs(1);
}
static void delete_timer(struct timer_data *t)
{
    disable_irqs();
    assert(!pending[context] || pending[context] == t);
    pending[context] = NULL;
    set_irqs(1);
}
static void notifier_send(notifier_t *n, uint32_t events)
{
    disable_irqs();
    n->events |= events;
    pthread_cond_broadcast(&changed);
    set_irqs(1);
}
static uint32_t notifier_wait(notifier_t *n, uint32_t clear, uint32_t need)
{
    disable_irqs();
    waits[context]++;
    pthread_cond_broadcast(&changed);
    while (!(n->events & need))
	pthread_cond_wait(&changed, &critical);
    uint32_t events = n->events;
    n->events &= ~clear;
    set_irqs(1);
    return events;
}
/* MUTEX_IMPLEMENTATION */

static void *timer_worker(void *arg __unused)
{
    disable_irqs();
    while (!timer_stop) {
	for (unsigned int i = 0; i <= MAX_THREAD; i++) {
	    struct timer_data *t = pending[i];
	    if (t && t->when <= timer_now()) {
		pending[i] = NULL;
		assert(!t->what(t));
	    }
	}
	struct timespec deadline;
	clock_gettime(CLOCK_REALTIME, &deadline);
	deadline.tv_nsec += 1000000;
	if (deadline.tv_nsec >= 1000000000) {
	    deadline.tv_sec++;
	    deadline.tv_nsec -= 1000000000;
	}
	pthread_cond_timedwait(&changed, &critical, &deadline);
    }
    set_irqs(1);
    return NULL;
}

static void reset_cache(void)
{
    sdc.status = sdc.fsstatus = 0;
    sdc.lbasize = sizeof media / SECTOR_SIZE;
    fail_write = false;
    heap_init();
}

static void cache_cases(void)
{
    BYTE data[16384], result[16384];
    for (size_t i = 0; i < sizeof media; i++)
	media[i] = (i / SECTOR_SIZE) ^ (i >> 4);
    reset_cache();
    memcpy(data, media + 31 * SECTOR_SIZE, sizeof data);
    assert(disk_read(0, result, 31, 32) == RES_OK);
    assert(!memcmp(result, data, sizeof data));
    for (size_t i = 0; i < sizeof data; i++)
	data[i] = i ^ (i >> 9) ^ 0xa5;
    assert(disk_write(0, data, 31, 32) == RES_OK);
    assert(disk_ioctl(0, CTRL_SYNC, NULL) == RES_OK);
    assert(!memcmp(media + 31 * SECTOR_SIZE, data, sizeof data));
    assert(disk_initialize(0) == 0);
    assert(disk_read(0, result, 31, 32) == RES_OK);
    assert(!memcmp(result, data, sizeof data));

    reset_cache();
    sdc.lbasize = 99;
    assert(disk_read(0, result, 98, 1) == RES_OK);
    assert(!memcmp(result, media + 98 * SECTOR_SIZE, SECTOR_SIZE));
    assert(disk_write(0, data, 96, 3) == RES_OK);
    assert(disk_ioctl(0, CTRL_SYNC, NULL) == RES_OK);
    assert(!memcmp(media + 96 * SECTOR_SIZE, data, 3 * SECTOR_SIZE));
    assert(disk_read(0, result, 98, 2) == RES_PARERR);
    assert(disk_write(0, data, UINT32_MAX, 2) == RES_PARERR);
    assert(disk_read(1, result, 0, 1) == RES_PARERR);
    assert(disk_ioctl(1, CTRL_SYNC, NULL) == RES_PARERR);
    assert(disk_ioctl(0, GET_SECTOR_COUNT, NULL) == RES_PARERR);

    reset_cache();
    assert(disk_write(0, data, 0, 32) == RES_OK);
    assert(disk_write(0, data, 32, 32) == RES_OK);
    fail_write = true;
    assert(disk_read(0, result, 64, 1) == RES_ERROR);
    assert(disk_ioctl(0, CTRL_SYNC, NULL) == RES_ERROR);
    assert(disk_read(0, result, 0, 32) == RES_OK);
    assert(!memcmp(result, data, sizeof data));
    fail_write = false;
    assert(disk_ioctl(0, CTRL_SYNC, NULL) == RES_OK);
    assert(!memcmp(media, data, sizeof data));
    assert(!memcmp(media + 32 * SECTOR_SIZE, data, sizeof data));
    sdc.status = sdc.fsstatus = STA_NOINIT;
    assert(disk_read(0, result, 0, 1) == RES_NOTRDY);
    memset(media, 0x39, SECTOR_SIZE);
    assert(disk_initialize(0) == 0);
    assert(disk_read(0, result, 0, 1) == RES_OK && result[0] == 0x39);

    reset_cache();
    unsigned int before = read_calls;
    assert(_sbrk(65536) == __heap_start);
    assert(_sbrk(1) == (void *)-1 && errno == ENOMEM);
    assert(_sbrk(PTRDIFF_MAX) == (void *)-1);
    assert(_sbrk(PTRDIFF_MIN) == __heap_end);
    assert(_sbrk(0) == __heap_start && read_calls == before);
}

static void *cache_reader(void *arg)
{
    BYTE data[SECTOR_SIZE];
    sector_t sector = (uintptr_t)arg;
    assert(disk_read(0, data, sector, 1) == RES_OK);
    assert(!memcmp(data, media + sector * SECTOR_SIZE, sizeof data));
    return NULL;
}

static void cache_concurrency(void)
{
    reset_cache();
    pause_read = true;
    read_entered = resume_read = false;
    max_io = 0;
    cache_waiters = 0;
    pthread_t a, b;
    assert(!pthread_create(&a, NULL, cache_reader, (void *)0));
    pthread_mutex_lock(&io);
    while (!read_entered)
	pthread_cond_wait(&io_changed, &io);
    pthread_mutex_unlock(&io);
    assert(!pthread_create(&b, NULL, cache_reader, (void *)32));
    pthread_mutex_lock(&io);
    while (!cache_waiters)
	pthread_cond_wait(&io_changed, &io);
    resume_read = true;
    pthread_cond_broadcast(&io_changed);
    pthread_mutex_unlock(&io);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    assert(max_io == 1);
}

static int acquired;
static bool unmount_request;
static FRESULT mount_result;
static void *mutex_waiter(void *arg __unused)
{
    context = 6;
    if (unmount_request) {
	mount_result = fatfs_mount(NULL, "", 0);
    } else {
	acquired = ff_mutex_take(0);
	if (acquired)
	    ff_mutex_give(0);
    }
    return NULL;
}

static pthread_t start_waiter(void)
{
    pthread_t thread;
    disable_irqs();
    waits[6] = 0;
    assert(!pthread_create(&thread, NULL, mutex_waiter, NULL));
    while (!waits[6])
	pthread_cond_wait(&changed, &critical);
    assert(mutexes[0].waiters & (1U << 6));
    set_irqs(1);
    return thread;
}

static void mutex_cases(void)
{
    assert(ff_mutex_create(0) && ff_mutex_create(FF_VOLUMES));
    assert(ff_mutex_take(0) && ff_mutex_take(0));
    pthread_t thread = start_waiter();
    ff_mutex_give(0);
    disable_irqs();
    assert(mutexes[0].owner == 4);
    notifier_send(&wake[6], MUTEX_GRANTED);
    while (waits[6] < 2)
	pthread_cond_wait(&changed, &critical);
    assert(mutexes[0].waiters & (1U << 6));
    set_irqs(1);
    ff_mutex_give(0);
    pthread_join(thread, NULL);
    assert(acquired && !mutexes[0].owner && !pending[6]);

    assert(ff_mutex_take(0));
    uint64_t start = timer_now();
    thread = start_waiter();
    pthread_join(thread, NULL);
    assert(!acquired && timer_now() - start >= FF_FS_TIMEOUT);
    assert(!mutexes[0].waiters && !pending[6]);
    ff_mutex_give(0);

    assert(ff_mutex_take(0));
    thread = start_waiter();
    disable_irqs();
    assert(pending[6]);
    pending[6]->what(pending[6]);
    ff_mutex_give(0);
    set_irqs(1);
    pthread_join(thread, NULL);
    assert(acquired && !mutexes[0].owner && !pending[6]);
}

static void put16(BYTE *p, unsigned int value)
{
    p[0] = value;
    p[1] = value >> 8;
}

static void format_media(void)
{
    memset(media, 0, sizeof media);
    media[0] = 0xeb; media[1] = 0x3c; media[2] = 0x90;
    memcpy(media + 3, "MAX80   ", 8);
    put16(media + 11, SECTOR_SIZE);
    media[13] = 1;
    put16(media + 14, 1);
    media[16] = 2;
    put16(media + 17, 512);
    put16(media + 19, sizeof media / SECTOR_SIZE);
    media[21] = 0xf8;
    put16(media + 22, 32);
    memcpy(media + 54, "FAT16   ", 8);
    put16(media + 510, 0xaa55);
    for (unsigned int sector = 1; sector <= 33; sector += 32) {
	put16(media + sector * SECTOR_SIZE, 0xfff8);
	put16(media + sector * SECTOR_SIZE + 2, 0xffff);
    }
    reset_cache();
}

static void *file_worker(void *arg)
{
    context = (uintptr_t)arg;
    char name[16];
    snprintf(name, sizeof name, "thread%u.bin", context);
    FIL file;
    BYTE data[16384], check[16384];
    memset(data, context, sizeof data);
    assert(f_open(&file, name, FA_CREATE_ALWAYS | FA_READ | FA_WRITE) == FR_OK);
    UINT count;
    for (unsigned int i = 0; i < 4; i++)
	assert(f_write(&file, data, sizeof data, &count) == FR_OK &&
	       count == sizeof data);
    assert(f_lseek(&file, 0) == FR_OK);
    for (unsigned int i = 0; i < 4; i++) {
	assert(f_read(&file, check, sizeof check, &count) == FR_OK &&
	       count == sizeof check);
	assert(!memcmp(check, data, sizeof data));
    }
    assert(f_close(&file) == FR_OK);
    return NULL;
}

static void file_cases(void)
{
    FATFS fs;
    FIL file, other;
    format_media();
    assert(fatfs_mount(&fs, "", 1) == FR_OK);
    assert(f_open(&file, "image.bin", FA_CREATE_ALWAYS | FA_READ | FA_WRITE)
	   == FR_OK);
    assert(f_open(&other, "image.bin", FA_READ) == FR_LOCKED);
    assert(f_unlink("image.bin") == FR_LOCKED);
    assert(f_rename("image.bin", "renamed.bin") == FR_LOCKED);
    assert(f_close(&file) == FR_OK);
    assert(f_open(&file, "image.bin", FA_READ) == FR_OK);
    assert(f_open(&other, "image.bin", FA_READ) == FR_OK);
    assert(f_close(&file) == FR_OK && f_close(&other) == FR_OK);

    FIL files[FF_FS_LOCK + 1];
    for (unsigned int i = 0; i < FF_FS_LOCK; i++) {
	char name[16];
	snprintf(name, sizeof name, "f%u.bin", i);
	assert(f_open(&files[i], name, FA_CREATE_ALWAYS | FA_WRITE) == FR_OK);
    }
    assert(f_open(&files[FF_FS_LOCK], "extra.bin", FA_CREATE_ALWAYS | FA_WRITE)
	   == FR_TOO_MANY_OPEN_FILES);
    assert(f_close(&files[0]) == FR_OK);
    assert(f_open(&files[FF_FS_LOCK], "extra.bin", FA_CREATE_ALWAYS | FA_WRITE)
	   == FR_OK);
    for (unsigned int i = 1; i <= FF_FS_LOCK; i++)
	assert(f_close(&files[i]) == FR_OK);

    pthread_t a, b;
    assert(!pthread_create(&a, NULL, file_worker, (void *)5));
    assert(!pthread_create(&b, NULL, file_worker, (void *)6));
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    assert(f_open(&file, "image.bin", FA_READ) == FR_OK);
    assert(ff_mutex_take(0));
    unmount_request = true;
    pthread_t thread = start_waiter();
    BYTE data;
    UINT count;
    assert(f_read(&file, &data, 1, &count) == FR_OK);
    ff_mutex_give(0);
    pthread_join(thread, NULL);
    assert(mount_result == FR_OK);
    assert(f_read(&file, &data, 1, &count) == FR_INVALID_OBJECT);
    assert(fatfs_mount(&fs, "", 1) == FR_OK);
    assert(f_open(&file, "image.bin", FA_READ) == FR_OK);
    assert(f_close(&file) == FR_OK);
    assert(fatfs_mount(NULL, "", 0) == FR_OK);
}

int main(void)
{
    pthread_t timer;
    assert(!pthread_create(&timer, NULL, timer_worker, NULL));
    cache_cases();
    cache_concurrency();
    mutex_cases();
    file_cases();
    disable_irqs();
    timer_stop = true;
    pthread_cond_broadcast(&changed);
    set_irqs(1);
    pthread_join(timer, NULL);
    puts("PASS: static heap/cache, boundary and partial transfers, writeback "
	 "retry, cache serialization, timed mutexes, file locks and remounts");
}
