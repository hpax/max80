/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#ifndef NOTIFIER_H
#define NOTIFIER_H

#include <stdint.h>
#include <riscv.h>

typedef struct notifier {
    uint32_t events;
    uint32_t waiters;
    uint32_t need;
} notifier_t;

_Static_assert(sizeof(notifier_t) == 12, "Notifier assembly requires three words");

#define NOTIFIER_INIT ((notifier_t){0,0,0})

/*
 * User mode only: wait for any bit in a nonzero wait_mask. Return all event
 * bits from the snapshot before atomically clearing clear_mask.
 */
__preserve_most uint32_t notifier_wait(notifier_t *notifier,
				     uint32_t clear_mask, uint32_t wait_mask);
/* Atomic OR; safe from machine context, unlike a blocking wait. */
__preserve_most void notifier_send(notifier_t *notifier, uint32_t events);

#endif /* NOTIFIER_H */
