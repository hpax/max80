/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#ifndef MYRISCV_GDBSTUB_H
#define MYRISCV_GDBSTUB_H

#include <common.h>
#include <stddef.h>
#include <stdint.h>
#include <sys.h>
#include <string.h>
#include <ioregs.h>

/* Must match the instantiated core, not necessarily rtl/params.sv. */
#define GDBSTUB_CONTEXTS	(MIN_THREAD+THREADS)
#define GDBSTUB_DEBUG_CONTEXT	CTX_DEBUG

/*
 * Return the number of bytes transferred, or <= 0 on transport failure.
 * Short transfers are allowed. Reads should block until data is available.
 */
int gdbstub_read(void *data, size_t size);
int gdbstub_write(const void *data, size_t size);

static inline void gdbstub_on_entry(void) { }
static inline void gdbstub_on_exit(void)  { }

/*
 * Return zero on success, nonzero if inaccessible. A failed write must not
 * modify the requested chunk.
 */
static inline int
gdbstub_read_memory(uint32_t address, void *data, size_t size)
{
    memcpy(data, (const void *)address, size);
    return 0;
}
static inline int
gdbstub_write_memory(uint32_t address, const void *data, size_t size)
{
    memcpy((void *)address, data, size);
    return 0;
}
static inline void
gdbstub_sync_memory(uint32_t address, size_t size)
{
    return sync_code((const void *)address, size);
}

/*
 * Called in the dedicated debug context. Returns zero when the client
 * resumes or detaches, -1 if the transport fails. The caller executes DRET
 * only after a successful return.
 */
int gdbstub_run(void);

#endif
