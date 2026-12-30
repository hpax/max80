#!/usr/bin/env python3
"""Test the actual timer queue's cancellation and IRQ rearming."""
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
HARNESS = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <limits.h>
#include <stdio.h>
#define __sbss
#define __hot
#define __noinline
#define unlikely(x) (!!(x))
#define TIMER_IRQ 1
#define IRQHANDLER(n,i) void irqhandler_##n##_##i(void)
static uint64_t now, TIMER_DEADLINE;
static unsigned int TIMER_ENABLE, enabled, callbacks;
static void mask_irq(unsigned int irq) { assert(irq == TIMER_IRQ); enabled = 0; }
static void unmask_irq(unsigned int irq) { assert(irq == TIMER_IRQ); enabled = 1; }
static uint64_t timer_now(void) { return now; }
#define read_timer(n) timer_now()
struct timer_data {
    uint64_t when;
    struct timer_data *next;
    bool (*what)(struct timer_data *);
    void *pvt;
};
/* IMPLEMENTATION */
static bool expired(struct timer_data *t) { (void)t; callbacks++; return false; }
int main(void)
{
    struct timer_data a = { .when = 50, .what = expired };
    struct timer_data b = { .when = 20, .what = expired };
    struct timer_data c = { .when = 80, .what = expired };
    struct timer_data absent = {0};
    timer_init();
    add_timer(&a); add_timer(&b); add_timer(&c);
    assert(head == &b && b.next == &a && a.next == &c);
    delete_timer(&a);
    assert(head == &b && b.next == &c && enabled && TIMER_DEADLINE == 20);
    delete_timer(&absent);
    assert(head == &b && enabled && TIMER_ENABLE && TIMER_DEADLINE == 20);
    delete_timer(&b);
    assert(head == &c && TIMER_DEADLINE == 80);
    now = 81;
    irqhandler_timer_0();
    assert(!head && callbacks == 1 && !TIMER_ENABLE);
    delete_timer(&c);
    assert(!head && !TIMER_ENABLE);
    puts("PASS: cancel middle/head/expired/absent timers and preserve IRQ rearming");
}
"""


def main():
    source = re.sub(r"^#include.*\n", "",
                    (ROOT / "timer.c").read_text(), flags=re.M)
    with tempfile.TemporaryDirectory(prefix="max80-timer-") as directory:
        path, binary = Path(directory) / "test.c", Path(directory) / "test"
        path.write_text(HARNESS.replace("/* IMPLEMENTATION */", source))
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-O2",
             "-Wall", "-Wextra", "-Werror", "-Wno-unused-variable",
             str(path), "-o", str(binary)],
            check=True,
        )
        subprocess.run([str(binary)], check=True, timeout=3)


if __name__ == "__main__":
    main()
