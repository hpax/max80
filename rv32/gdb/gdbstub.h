/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#ifndef MYRISCV_GDBSTUB_H
#define MYRISCV_GDBSTUB_H

#include <compiler.h>
#include <sys.h>
#include <ioregs.h>
#include <riscv.h>

/* Must match the instantiated core, not necessarily rtl/params.sv. */
#define GDBSTUB_CONTEXTS	(MAX_THREAD + 1)
#define GDBSTUB_DEBUG_CONTEXT	CTX_DEBUG

#ifndef __ASSEMBLER__

#include <common.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/*
 * True if ctx corresponds to a valid user (thread) context
 */
static inline bool user_context_valid(unsigned int ctx)
{
    return ctx > GDBSTUB_DEBUG_CONTEXT && ctx < GDBSTUB_CONTEXTS;
}

/*
 * True if ctx corresponds to a valid context
 */
static inline bool context_valid(unsigned int ctx)
{
    return user_context_valid(ctx) || ctx < GDBSTUB_DEBUG_CONTEXT;
}

/*
 * Return 0 if OK, and -1 on failure.
 * Reads should block until data is available, write until all data
 * bytes can be sent.
 */
int gdbstub_read_byte(void);
int gdbstub_write(const void *data, size_t size);

/* Initialize after loading target memory, not on debug entry or resume. */
void gdbstub_init_state(void);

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
 * DCSR register parsing
 */
#define DCSR_STEP 0x00000004
static inline uint32_t get_dcsr(void)
{
    unsigned int dcsr_val;
    asm volatile("csrr %0, dcsr" : "=r" (dcsr_val));
    return dcsr_val;
}
static inline __constfunc unsigned int dcsr_context(uint32_t dcsr)
{
    return (dcsr >> 21) & 31;
}
static inline __constfunc bool dcsr_step(uint32_t dcsr)
{
    return !!(dcsr & DCSR_STEP);
}
static inline __constfunc unsigned int dcsr_cause(uint32_t dcsr)
{
    return (dcsr >> 6) & 63;
}

/*
 * Contexts as before debug entry, without the csrr() register clobbers.
 * Re-read them after debugger commands that change the resume context.
 */
static inline unsigned int sys_context(void)
{
    return dcsr_context(get_dcsr());
}
static inline unsigned int user_context(void)
{
    unsigned int uctx;
    asm volatile("csrr %0, pa.user_context" : "=r" (uctx));
    return uctx;
}

/*
 * Register descriptions
 */
enum gdbstub_regclass {
    RC_END,
    RC_GENERAL,
    RC_USER,
    RC_CSR,
};
enum gdbstub_regtype {
    RS_NA,
    RS_RA,
    RS_SP,
    RS_FP,
    RS_ARG,
    RS_PC,
    RS_TIMER
};
enum gdbstub_regflags {
    RF_XREG	= 1,
    RF_RO	= 2,
    RF_64	= 4
};

struct gdbstub_regs {
    uint16_t nr;
    uint16_t offset;
    uint8_t class;
    uint8_t type;
    uint8_t flags;
    const char *name;
};

extern const struct gdbstub_regs gdbstub_regs[];
extern const size_t gdbstub_nregs;

/*
 * Called in the dedicated debug context. Returns zero when the client
 * resumes or detaches, -1 if the transport fails. The caller executes DRET
 * only after a successful return.
 *
 * The caller passes in the cause code from dcsr (in mcause format.)
 */
__preserve_none int gdbstub_run(unsigned int cause, uint32_t dcsr);

/*
 * Parse a hexadecimal word (8 digits)
 */
int gdbstub_parse_word(const char *p, uint32_t *val);

/*
 * Create a hexadecimal word (8 digits)
 */
char *gdbstub_hexword(char *p, uint32_t val);

/*
 * Get or set registers by register number
 */
int gdbstub_get_register(unsigned int reg, unsigned int thread, uint64_t *val);
int gdbstub_set_register(unsigned int reg, unsigned int thread, uint32_t val);
void gdbstub_init_regs(void);
void gdbstub_flush_regs(void);
size_t gdbstub_get_all_registers(char *data, unsigned int thread);
int gdbstub_set_all_registers(const char *data, unsigned int thread);

/*
 * Controls which exceptions are redirected to the gdbstub
 */
struct gdbstub_opts {
    uint32_t xcp;		/* Exception mask */
    uint32_t ctrap;		/* CTRAP mask */
    uint32_t resv[2];		/* Reserved */
};
extern char ___dbg_stack[STACK_SIZE];
static inline __constfunc struct gdbstub_opts *gdbstub_opts_ptr(void)
{
    return (struct gdbstub_opts *)(&___dbg_stack[STACK_SIZE - 16]);
}
static inline void gdbstub_catch_exceptions(uint32_t xmask, uint32_t cmask)
{
    struct gdbstub_opts  * const gdbstub_opts = gdbstub_opts_ptr();
    const uint32_t dcsr_ebreak = (1 << 15) | (1 << 12);
    const uint32_t haltreq_mask = (1 << MCAUSE_HALTREQ)|(1 << MCAUSE_STEP);

    xmask &= ~haltreq_mask;
    gdbstub_opts->xcp   = xmask | haltreq_mask;
    gdbstub_opts->ctrap = cmask;
    gdbstub_opts->resv[0] = 0xdeadbeef;
    gdbstub_opts->resv[1] = 0xfeedface;

    if (xmask | cmask)
	csrs(dcsr, dcsr_ebreak);
    else
	csrc(dcsr, dcsr_ebreak);
}

#endif /* !__ASSEMBLER__ */
#endif
