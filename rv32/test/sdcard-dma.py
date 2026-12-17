#!/usr/bin/env python3
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
"""Run the actual SD DMA helpers against a blocking host IRQ/MMIO model."""
import os
from pathlib import Path
import re
import shutil
import subprocess


ROOT = Path(__file__).resolve().parents[1]
BUILD = Path("test") / f".sdcard-dma-{os.getpid()}"


def function(source, name):
    match = re.search(
        rf"^(?:static )?(?:uint32_t|int|void|DSTATUS) {name}\([^)]*\)\n\{{.*?\n\}}",
        source, re.M | re.S,
    )
    if not match:
        raise RuntimeError(f"Cannot find {name}")
    return match.group()


HARNESS = r"""
#define _GNU_SOURCE
#include <assert.h>
#include <limits.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define min(a,b) ({ __auto_type _a = (a); __auto_type _b = (b); \
                   _a < _b ? _a : _b; })
#define SECTOR_SHIFT 9
#define SECTOR_SIZE 512U
#define STA_NOINIT 1
#define STA_NODISK 2
#define SDCARD_IRQ 3
#define SDCARD_PRESENT_POLL 8
#define SDRAM_ADDR 0x40000000U
#define SDRAM_BITS 25
typedef unsigned char DSTATUS;
typedef unsigned char BYTE;
typedef unsigned int sector_t;
typedef pthread_mutex_t rmutex_t;
typedef struct { unsigned int tokens; } sem_t;
static pthread_mutex_t event = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static rmutex_t sdcard_mutex;
static sem_t sdcard_completion;
static unsigned char sdcard_bounce[SECTOR_SIZE];
static struct { DSTATUS status, fsstatus; int card_type; } sdc;
static volatile uintptr_t regs[8];
#define IODEVL(dev,n) regs[n]
#define IODEVRL(dev,n) regs[n]
#define IODEVB1(dev,n) regs[n]
static unsigned int calls, sem_waiting, slept, masked = 1, early, spurious;
static bool active;
static bool prepared;
static bool completion_needs_fence;
static uintptr_t prepared_addr;
static uint32_t prepared_arg, prepared_count;
static unsigned int fail_at, fail_done, fail_error, fence_count;
static unsigned int led_on, led_off, mutex_depth, poll_calls;
static unsigned int reset_requested, reset_queued, reset_finished;
static uint32_t now;
static struct { uintptr_t addr; uint32_t arg, count, write; } desc[16];
static void irqhandler_sdcard_0(void);
#define IRQHANDLER(dev,n) void irqhandler_##dev##_##n(void)
static void mask_irq(unsigned int irq)
{
    assert(irq == SDCARD_IRQ);
    masked = 1;
}
static void sem_up(sem_t *sem)
{
    pthread_mutex_lock(&event);
    sem->tokens++;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&event);
}
static void rmutex_get(rmutex_t *mutex)
{
    if (pthread_mutex_trylock(mutex)) {
        pthread_mutex_lock(&event);
        reset_queued = 1;
        pthread_cond_broadcast(&changed);
        pthread_mutex_unlock(&event);
        assert(!pthread_mutex_lock(mutex));
    }
    mutex_depth++;
}
static bool rmutex_try_get(rmutex_t *mutex)
{
    if (pthread_mutex_trylock(mutex))
        return false;
    mutex_depth++;
    return true;
}
static void rmutex_put(rmutex_t *mutex)
{
    assert(mutex_depth);
    mutex_depth--;
    assert(!pthread_mutex_unlock(mutex));
}
static void sdcard_led_on(void) { assert(mutex_depth); led_on++; }
static void sdcard_led_off(void) { assert(mutex_depth); led_off++; }
#define con_printf(...) ((void)0)
#define con_puts(...) ((void)0)
static uint32_t timer_count(void) { return now; }
static DSTATUS sdcard_present_check(void)
{
    assert(mutex_depth);
    poll_calls++;
    return sdc.status;
}
static DSTATUS sdcard_init_locked(void)
{
    assert(mutex_depth);
    sdc.status = 0;
    return sdc.status;
}
"""

MODEL = r"""
static void complete(void)
{
    unsigned int n = calls - 1;
    unsigned int done = calls == fail_at ? fail_done : desc[n].count;
    unsigned int error = calls == fail_at ? fail_error : 0;
    unsigned char *p = (void *)desc[n].addr;
    uint32_t lba = desc[n].arg;
    if (p != sdcard_bounce &&
        desc[n].addr + desc[n].count * SECTOR_SIZE > 0x42000000U) {
        done = 0;
        error = SDCARD_DMA_ERR_RANGE;
    }
    if (sdc.card_type == 1)
        lba >>= SECTOR_SHIFT;
    for (unsigned int i = 0; i < done; i++) {
        if (desc[n].write) {
            for (unsigned int j = 0; j < SECTOR_SIZE; j++)
                assert(p[i * SECTOR_SIZE + j] == (unsigned char)(lba + i));
        } else {
            memset(p + i * SECTOR_SIZE, lba + i, SECTOR_SIZE);
        }
    }
    SDCARD_DMA_DONE = done;
    SDCARD_DMA_CTRL = SDCARD_DMA_COMPLETE | (error << 8);
    active = false;
    completion_needs_fence = true;
}
static void fence(void)
{
    fence_count++;
    if (completion_needs_fence) {
        completion_needs_fence = false;
        return;
    }
    if (!active && (SDCARD_DMA_CTRL & SDCARD_DMA_START)) {
        assert(masked && mutex_depth && calls < 16);
        assert(prepared && prepared_addr == SDCARD_DMA_ADDR);
        assert(prepared_arg == SDCARD_DMA_ARG &&
               prepared_count == SDCARD_DMA_COUNT);
        prepared = false;
        assert(SDCARD_DMA_COUNT && SDCARD_DMA_COUNT <= 65535);
        unsigned int n = calls++;
        desc[n].addr = SDCARD_DMA_ADDR;
        desc[n].arg = SDCARD_DMA_ARG;
        desc[n].count = SDCARD_DMA_COUNT;
        desc[n].write = !!(SDCARD_DMA_CTRL & SDCARD_DMA_WRITE);
        assert(desc[n].addr == (uintptr_t)sdcard_bounce ||
               (desc[n].addr >= 0x40000000U && desc[n].addr < 0x42000000U));
        active = true;
        SDCARD_DMA_CTRL = SDCARD_DMA_BUSY;
        if (early)
            complete();
    } else if (!active && !prepared) {
        prepared = true;
        prepared_addr = SDCARD_DMA_ADDR;
        prepared_arg = SDCARD_DMA_ARG;
        prepared_count = SDCARD_DMA_COUNT;
    }
}
static void unmask_irq(unsigned int irq)
{
    assert(irq == SDCARD_IRQ && masked && calls && !prepared);
    assert(SDCARD_DMA_CTRL & (SDCARD_DMA_BUSY | SDCARD_DMA_COMPLETE));
    masked = 0;
    if (spurious || (SDCARD_DMA_CTRL & SDCARD_DMA_COMPLETE)) {
        spurious = 0;
        irqhandler_sdcard_0();
    }
}
static void sem_down(sem_t *sem)
{
    pthread_mutex_lock(&event);
    while (!sem->tokens) {
        slept++;
        sem_waiting = 1;
        pthread_cond_broadcast(&changed);
        pthread_cond_wait(&changed, &event);
    }
    sem->tokens--;
    sem_waiting = 0;
    pthread_mutex_unlock(&event);
}
static void *engine(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&event);
    while (!sem_waiting || (reset_requested && !reset_queued))
        pthread_cond_wait(&changed, &event);
    assert(!masked && mutex_depth && !reset_finished);
    unsigned int previous_polls = poll_calls;
    assert(disk_status(0) == (sdc.fsstatus | sdc.status));
    assert(sdcard_present_poll() == sdc.status);
    assert(poll_calls == previous_polls && active);
    complete();
    pthread_mutex_unlock(&event);
    irqhandler_sdcard_0();
    return NULL;
}
static void prepare(void)
{
    assert(masked && !sdcard_completion.tokens && !mutex_depth && !active);
    memset((void *)regs, 0, sizeof regs);
    memset(desc, 0, sizeof desc);
    prepared = false;
    calls = early = spurious = slept = fence_count = 0;
    fail_at = fail_done = fail_error = 0;
    led_on = led_off = reset_requested = reset_queued = reset_finished = 0;
    sdc.status = sdc.fsstatus = 0;
    sdc.card_type = 2;
}
static void checked(void)
{
    assert(masked && !sdcard_completion.tokens && !mutex_depth);
    assert(led_on == 1 && led_off == 1 && fence_count >= 3 * calls);
}
static void *resetter(void *unused)
{
    (void)unused;
    sdcard_reset();
    reset_finished = 1;
    return NULL;
}
int main(void)
{
    pthread_mutexattr_t attr;
    assert(!pthread_mutexattr_init(&attr));
    assert(!pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE));
    assert(!pthread_mutex_init(&sdcard_mutex, &attr));
    void *dram = mmap((void *)0x40000000U, 0x2000000U,
                     PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    assert(dram == (void *)0x40000000U);
    unsigned char *unaligned = (unsigned char *)dram + 1;
    unsigned char local[3 * SECTOR_SIZE + 1];
    pthread_t hardware, other;

    /* A real blocked wait, and an IRQ received before sem_down. */
    prepare();
    assert(!pthread_create(&hardware, NULL, engine, NULL));
    assert(sdcard_read_sectors(unaligned, 7, 2) == 2);
    assert(!pthread_join(hardware, NULL));
    assert(slept && calls == 1 && desc[0].addr == (uintptr_t)unaligned);
    assert(unaligned[0] == 7 && unaligned[SECTOR_SIZE] == 8);
    checked();
    prepare();
    early = 1;
    assert(sdcard_read_sectors(unaligned, 9, 2) == 2);
    assert(!slept && calls == 1);
    checked();

    /* A stale ready level must not be mistaken for DMA completion. */
    prepare();
    spurious = 1;
    assert(!pthread_create(&hardware, NULL, engine, NULL));
    assert(sdcard_read_sectors(unaligned, 10, 1) == 1);
    assert(!pthread_join(hardware, NULL));
    assert(slept && unaligned[0] == 10);
    checked();

    /* The 16-bit count limit splits direct DMA without losing an LBA. */
    prepare();
    early = 1;
    assert(sdcard_read_sectors(dram, 0, 65536) == 65536);
    assert(calls == 2 && desc[0].count == 65535 && desc[1].count == 1);
    assert(desc[1].arg == 65535 && desc[1].addr == 0x41fffe00U);
    checked();
    prepare();
    early = 1;
    assert(!sdcard_read_sectors((void *)0x41fffe01U, 0, 1));
    assert(calls == 1 && desc[0].addr == 0x41fffe01U);
    checked();

    /* Non-SDRAM reads/writes bounce one sector; classic cards use bytes. */
    prepare();
    early = 1;
    sdc.card_type = 1;
    assert(sdcard_read_sectors(local + 1, 11, 3) == 3);
    assert(calls == 3 && desc[0].arg == 11 * SECTOR_SIZE);
    assert(desc[2].arg == 13 * SECTOR_SIZE && local[1] == 11);
    checked();
    prepare();
    early = 1;
    for (unsigned int i = 0; i < 3; i++)
        memset(local + 1 + i * SECTOR_SIZE, 11 + i, SECTOR_SIZE);
    assert(sdcard_write_sectors(local + 1, 11, 3) == 3);
    assert(calls == 3 && desc[2].write && desc[2].arg == 13);
    checked();
    prepare();
    early = 1;
    memset(unaligned, 17, SECTOR_SIZE);
    memset(unaligned + SECTOR_SIZE, 18, SECTOR_SIZE);
    assert(sdcard_write_sectors(unaligned, 17, 2) == 2);
    assert(calls == 1 && desc[0].write);
    checked();

    /* Preserve partial completion, and never copy a failed bounce read. */
    prepare();
    early = fail_at = fail_done = 1;
    fail_error = SDCARD_DMA_ERR_CRC;
    assert(sdcard_read_sectors(unaligned, 20, 3) == 1);
    assert(sdc.status == STA_NOINIT && sdc.fsstatus == STA_NOINIT && calls == 1);
    checked();
    prepare();
    early = fail_at = 1;
    fail_error = SDCARD_DMA_ERR_REMOVED;
    memset(local, 0xa5, sizeof local);
    assert(sdcard_read_sectors(local + 1, 20, 3) == 0);
    assert(local[1] == 0xa5 && sdc.status == (STA_NOINIT | STA_NODISK));
    assert(sdc.fsstatus == sdc.status);
    checked();
    prepare();
    early = fail_at = fail_done = 1;
    fail_error = SDCARD_DMA_ERR_WRITE;
    for (unsigned int i = 0; i < 3; i++)
        memset(unaligned + i * SECTOR_SIZE, 30 + i, SECTOR_SIZE);
    assert(sdcard_write_sectors(unaligned, 30, 3) == 1 && calls == 1);
    checked();
    prepare();
    early = fail_at = 1;
    assert(sdcard_read_sectors(unaligned, 0, 3) == 0 && calls == 1);
    assert(sdc.status & STA_NOINIT);
    checked();
    for (unsigned int error = 1; error <= 9; error++) {
        prepare();
        early = fail_at = fail_done = 1;
        fail_error = error;
        assert(sdcard_read_sectors(unaligned, 0, 1) == 1);
        assert(sdc.status & STA_NOINIT);
        assert(sdc.fsstatus & STA_NOINIT);
        assert(!!(sdc.status & STA_NODISK) == (error == SDCARD_DMA_ERR_REMOVED));
        assert(!sdcard_read_sectors(unaligned, 1, 1) && calls == 1);
        checked();
    }

    /* Command address limits must not silently wrap into sector zero. */
    prepare();
    early = 1;
    sdc.card_type = 1;
    assert(sdcard_read_sectors(unaligned, UINT32_MAX >> 9, 2) == 1);
    assert(calls == 1 && desc[0].arg == 0xfffffe00U);
    checked();
    prepare();
    early = 1;
    assert(sdcard_read_sectors(unaligned, UINT32_MAX, 2) == 1);
    assert(calls == 1 && desc[0].arg == UINT32_MAX);
    checked();
    prepare();
    assert(!sdcard_read_sectors((void *)(UINTPTR_MAX - 255), 0, 1));
    assert(!calls && !led_on);

    /* Reset cannot invalidate the shared descriptor or bounce buffer in flight. */
    prepare();
    reset_requested = 1;
    rmutex_get(&sdcard_mutex);
    assert(!pthread_create(&other, NULL, resetter, NULL));
    assert(!pthread_create(&hardware, NULL, engine, NULL));
    assert(sdcard_read_sectors(local + 1, 23, 1) == 1);
    assert(!pthread_join(hardware, NULL));
    assert(!reset_finished && local[1] == 23);
    rmutex_put(&sdcard_mutex);
    assert(!pthread_join(other, NULL));
    assert(reset_finished && sdc.status == STA_NOINIT);
    checked();

    prepare();
    sdc.status = STA_NOINIT;
    assert(!sdcard_read_sectors(dram, 0, 1));
    assert(!sdcard_write_sectors(dram, 0, -1));
    assert(!sdcard_read_sectors(dram, 0, 0) && !calls && !led_on);
    assert(!sdcard_init());
    now = SDCARD_PRESENT_POLL;
    assert(!disk_status(0) && poll_calls == 1);
    assert(!sdcard_present_poll() && poll_calls == 1);
    assert(disk_status(1) == (STA_NOINIT | STA_NODISK));
    assert(masked && !mutex_depth);
    assert(!munmap(dram, 0x2000000U));
    puts("PASS: START ordering, blocking/early/stale IRQ, nonblocking status, "
         "descriptors, bounce, error reinitialization, serialization");
    return 0;
}
"""


def main():
    os.chdir(ROOT)
    source = (ROOT / "sdcard.c").read_text()
    registers = "\n".join(
        line for line in (ROOT / "ioregs.h").read_text().splitlines()
        if line.startswith("#define SDCARD_")
    )
    irq = re.search(r"^IRQHANDLER\(sdcard,0\)\n\{.*?\n\}", source, re.M | re.S)
    helpers = "\n\n".join(function(source, name) for name in (
        "sdcard_dma", "sdcard_transfer", "sdcard_read_sectors",
        "sdcard_write_sectors", "sdcard_present_poll", "sdcard_reset",
        "sdcard_init", "disk_status",
    ))
    BUILD.mkdir()
    try:
        output = BUILD / "sdcard-dma"
        fixture = BUILD / "sdcard-dma.c"
        fixture.write_text(
            HARNESS + registers + "\n"
            "static void fence(void);\n"
            "static void unmask_irq(unsigned int);\n"
            "static void sem_down(sem_t *);\n"
            + irq.group() + "\n" + helpers + "\n" + MODEL
        )
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra",
             "-Werror", "-pthread", str(fixture), "-o", str(output)],
            check=True,
        )
        subprocess.run([str(output)], check=True, timeout=15)
    finally:
        shutil.rmtree(BUILD)


if __name__ == "__main__":
    main()
