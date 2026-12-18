#!/usr/bin/env python3
# Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com>
"""Exercise the debugger receive routine with idle gaps and BREAK events."""
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]

HARNESS = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#define likely(x) (x)
#define unlikely(x) (x)
#define DEBUG_TTY 2
#define TTY_IRQ 3
#define TTY_STATUS(n) (*read_status(n))
#define TTY_DATA(n) (*read_data(n))

static uint16_t status;
static uint8_t data;
static unsigned int waits, idle_left;

static uint16_t *read_status(unsigned int channel)
{
    assert(channel == DEBUG_TTY);
    return &status;
}

static uint8_t *read_data(unsigned int channel)
{
    assert(channel == DEBUG_TTY);
    assert(!(status & TTY_STATUS_RX_EMPTY));
    return &data;
}

static void waitfor(unsigned int irq)
{
    assert(irq == TTY_IRQ + DEBUG_TTY);
    assert(status & TTY_STATUS_RX_EMPTY);
    assert(!(status & TTY_STATUS_RX_BREAK));
    assert(idle_left);
    waits++;
    if (!--idle_left)
        status &= ~TTY_STATUS_RX_EMPTY;
}
"""

TEST = r"""
int main(void)
{
    /* USB packet boundaries can leave gaps before any protocol byte. */
    const char *packet =
        "+$qSupported:xmlRegisters=i386,arm,mips,arc,riscv#00";
    for (unsigned int connected = 0; connected < 2; connected++) {
        for (const char *p = packet; *p; p++) {
            unsigned int flags = connected ?
                TTY_STATUS_USB_CONFIG | TTY_STATUS_DTR_IN : 0;
            status = flags | TTY_STATUS_RX_EMPTY;
            data = *p;
            waits = 0;
            idle_left = 2;
            assert(gdbstub_read_byte() == *p);
            assert(waits == 2 && !idle_left);
            assert(status == flags);
        }
    }

    /* An actual BREAK is returned and cleared without waiting for data. */
    status = TTY_STATUS_RX_EMPTY | TTY_STATUS_RX_BREAK |
        TTY_STATUS_USB_CONFIG | TTY_STATUS_DTR_IN;
    waits = idle_left = 0;
    assert(gdbstub_read_byte() == 3);
    assert(!waits);
    assert(status == TTY_STATUS_RX_BREAK);

    /* Queued data retains priority over a pending BREAK. */
    status = TTY_STATUS_RX_BREAK | TTY_STATUS_USB_CONFIG;
    data = '+';
    assert(gdbstub_read_byte() == '+');
    assert(status == (TTY_STATUS_RX_BREAK | TTY_STATUS_USB_CONFIG));
    puts("PASS: debugger idle gaps, BREAK detection and clearing, queued data");
    return 0;
}
"""


def main():
    source = (ROOT / "gdb/io.c").read_text()
    receive = re.search(r"^int gdbstub_read_byte\(void\)\n\{.*?\n\}",
                        source, re.M | re.S)
    if not receive:
        raise RuntimeError("Cannot find gdbstub_read_byte")
    registers = "\n".join(
        line for line in (ROOT / "ioregs.h").read_text().splitlines()
        if line.startswith("#define TTY_STATUS_")
    )
    with tempfile.TemporaryDirectory(prefix="max80-gdbio-") as directory:
        build = Path(directory)
        fixture = build / "gdbio.c"
        binary = build / "gdbio"
        fixture.write_text(
            registers + "\n" + HARNESS + receive.group() + "\n" + TEST
        )
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra",
             "-Werror", str(fixture), "-o", str(binary)], check=True,
        )
        subprocess.run([str(binary)], check=True, timeout=5)


if __name__ == "__main__":
    main()
