#!/usr/bin/env python3
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
"""Check runtime flash ownership using the actual ROM update entry points."""
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]

HARNESS = r"""
#include <assert.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef pthread_mutex_t rmutex_t;
static rmutex_t rom_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t event = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static _Thread_local bool held;
static bool entered, contended, release_sd, pause_sd, valid;
static unsigned int file_calls, data_calls, memory_calls, error_at, shutdowns;
static jmp_buf reboot;
struct spiflash { const void *ops; };
static const int max80_spiflash_ops;
union board_info_block {
    struct { unsigned int len; } i;
    unsigned char b[64];
};
static union board_info_block board_info_raw, board_info_rom;
#define BOARDINFO_SIZE 64
#define BOARDINFO_ADDR 0xff000
#define SYS_BOARDFPGA 2
#define SYS_RESET_RECONFIG 1
#define con_puts(...) ((void)0)
#define con_printf(...) ((void)0)

static void rmutex_get(rmutex_t *mutex)
{
    assert(!held);
    if (pthread_mutex_trylock(mutex)) {
        pthread_mutex_lock(&event);
        contended = true;
        pthread_cond_broadcast(&changed);
        pthread_mutex_unlock(&event);
        assert(!pthread_mutex_lock(mutex));
    }
    held = true;
}
static void rmutex_put(rmutex_t *mutex)
{
    assert(held);
    held = false;
    assert(!pthread_mutex_unlock(mutex));
}
static void rom_spiflash_init(struct spiflash *flash)
{
    assert(held);
    flash->ops = NULL;
}
static int spiflash_flash_file(struct spiflash *flash, void *buf, size_t len)
{
    (void)flash; (void)buf; (void)len;
    assert(held);
    return ++memory_calls == error_at;
}
static void udelay(unsigned int delay)
{
    assert(delay == 500000 && !held);
}
static _Noreturn void shutdown(unsigned int type)
{
    assert(type == SYS_RESET_RECONFIG && !held);
    shutdowns++;
    longjmp(reboot, 1);
}
static void rom_flash_from_sdcard_file(const char *filename)
{
    assert(held && filename[0] == '/');
    file_calls++;
    pthread_mutex_lock(&event);
    if (pause_sd) {
        entered = true;
        pthread_cond_broadcast(&changed);
        while (!release_sd)
            pthread_cond_wait(&changed, &event);
        pause_sd = false;
    }
    pthread_mutex_unlock(&event);
}
static bool boardinfo_valid(const void *info)
{
    (void)info;
    assert(held);
    return valid;
}
static void spiflash_flash_data(struct spiflash *flash, unsigned int addr,
                               const void *src, size_t len)
{
    (void)flash;
    assert(held && addr == BOARDINFO_ADDR &&
           src == &board_info_raw && len == BOARDINFO_SIZE);
    data_calls++;
}
static void romcopy_download_boardinfo(void *dst)
{
    assert(held && dst == &board_info_rom);
    memcpy(dst, &board_info_raw, sizeof board_info_raw);
}
static void boardinfo_init(void) { assert(held); }
static void wait_romcopy_done(void) { assert(held); }
"""

TEST = r"""
static void *sd_worker(void *arg)
{
    rom_flash_from_sdcard();
    return arg;
}
static void *board_worker(void *arg)
{
    rom_update_boardinfo();
    return arg;
}
int main(void)
{
    rom_update_boardinfo(); /* Invalid metadata must release the lock. */
    assert(!held && !data_calls);
    valid = true;
    rom_update_boardinfo(); /* Unchanged metadata must release it too. */
    assert(!held && !data_calls);
    for (error_at = 1; error_at <= 2; error_at++) {
        memory_calls = 0;
        rom_flash_from_memory(NULL, 0);
        assert(!held && memory_calls == error_at && !shutdowns);
    }
    error_at = memory_calls = 0;
    if (!setjmp(reboot))
        rom_flash_from_memory(NULL, 0);
    assert(!held && shutdowns == 1 && memory_calls == 2);

    board_info_raw.i.len = 16;
    pause_sd = true;
    pthread_t sd, board;
    assert(!pthread_create(&sd, NULL, sd_worker, NULL));
    pthread_mutex_lock(&event);
    while (!entered)
        pthread_cond_wait(&changed, &event);
    assert(!pthread_create(&board, NULL, board_worker, NULL));
    while (!contended)
        pthread_cond_wait(&changed, &event);
    assert(!data_calls);
    release_sd = true;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&event);
    assert(!pthread_join(sd, NULL));
    assert(!pthread_join(board, NULL));
    assert(file_calls == 2 && data_calls == 1);
    puts("PASS: serialized runtime flash, early-error unlocks and unlocked reboot");
}
"""


def main():
    source = (ROOT / "romcopy.c").read_text()
    functions = []
    for name in ("rom_flash_from_memory", "rom_flash_from_sdcard",
                 "rom_update_boardinfo"):
        match = re.search(rf"^void {name}\([^)]*\)\n\{{.*?^\}}",
                          source, re.M | re.S)
        if not match:
            raise RuntimeError(f"Cannot find {name}")
        functions.append(match.group())
    with tempfile.TemporaryDirectory(prefix="max80-romcopy-") as directory:
        fixture = Path(directory) / "romcopy.c"
        binary = Path(directory) / "romcopy"
        fixture.write_text("\n".join([HARNESS, *functions, TEST]))
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-O2", "-pthread",
             "-Wall", "-Wextra", "-Werror", str(fixture), "-o", str(binary)],
            check=True,
        )
        subprocess.run([str(binary)], check=True, timeout=10)


if __name__ == "__main__":
    main()
