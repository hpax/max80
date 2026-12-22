/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "common.h"
#include "io.h"
#include "console.h"
#include "services.h"

/*
 * Do a clean shutdown and reboot
 */
no_return shutdown(unsigned int type)
{
    /* Finish any SD card I/O and unmount the SD card */
    filesystem_shutdown();

    con_puts("Rebooting...\n");
    reset(type);
}
