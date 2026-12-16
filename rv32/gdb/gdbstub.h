/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#ifndef MYRISCV_GDBSTUB_H
#define MYRISCV_GDBSTUB_H

#include <sys.h>
#include <ioregs.h>
#include <riscv.h>

/* Must match the instantiated core, not necessarily rtl/params.sv. */
#define GDBSTUB_CONTEXTS	(MIN_THREAD+THREADS)
#define GDBSTUB_DEBUG_CONTEXT	CTX_DEBUG
#define GDB_TTY			2

#ifndef __ASSEMBLER__

#include <common.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
/*
 * Return 0 if OK, and -1 on failure.
 * Reads should block until data is available, write until all data
 * bytes can be sent.
 */
int gdbstub_read_byte(void);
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
 *
 * The caller passes in the cause code from dcsr (in mcause format.)
 */
__preserve_none int gdbstub_run(unsigned int cause, uint32_t dcsr);

/*
 * Controls which exceptions are redirected to the gdbstub
 */
struct gdbstub_opts {
    uint32_t xcp;		/* Exception mask */
    uint32_t ctrap;		/* CTRAP mask */
    bool init;			/* Stub initialized */
};
extern char ___dbg_stack[];
static inline struct gdbstub_opts *gdbstub_opts_ptr(void)
{
    return (struct gdbstub_opts *)&___dbg_stack[STACK_SIZE - 16];
}
static inline void gdbstub_catch_exceptions(uint32_t xmask, uint32_t cmask)
{
    struct gdbstub_opts  * const gdbstub_opts = gdbstub_opts_ptr();
    const uint32_t dcsr_ebreak = (1 << 15) | (1 << 12);
    const uint32_t haltreq_mask = 1 << MCAUSE_HALTREQ;

    xmask &= ~haltreq_mask;
    gdbstub_opts->xcp   = xmask | haltreq_mask;
    gdbstub_opts->ctrap = cmask;

    if (xmask | cmask)
	csrs(dcsr, dcsr_ebreak);
    else
	csrc(dcsr, dcsr_ebreak);
}

#endif /* !__ASSEMBLER__ */
#endif
