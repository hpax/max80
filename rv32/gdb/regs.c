/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "gdbstub.h"
#include "gdbstub_arch.h"
#include "regstbl.h"
#include <thread.h>
#include <riscv.h>

static int loaded_context;
static bool dirty;

/* Swap the GPR context in or out. Call with -1 to flush a dirty context */
static __noinline uint32_t *gpr_ptr(int context)
{
    static uint32_t gprs[32];

    if (context == loaded_context)
	return gprs;

    if (dirty) {
	debug_wrregs(gprs, loaded_context);
	dirty = false;
    }

    if (context >= 0) {
	loaded_context = context;
	debug_rdregs(gprs, context);
    }

    return gprs;
}

void gdbstub_init_regs(void)
{
    loaded_context = -1;
    dirty = false;
}

void gdbstub_flush_regs(void)
{
    gpr_ptr(-1);
}

#define read_timer(name)				\
    ({							\
	uint32_t l, h[2];				\
	asm volatile("csrr %0, " #name "h ; "		\
		     "csrr %1, " #name " ; "		\
		     "csrr %2, " #name "h"		\
		     : "=r" (h[0]),			\
		       "=r" (l),			\
		       "=r" (h[1]));			\
	uint64_t v = h[(int32_t)l >= 0];			\
	v = (v << 32) + l;				\
	v;						\
    })

/* Returns the length in bytes, or 0 if unknown */
int gdbstub_get_register(unsigned int reg, unsigned int thread, uint64_t *val)
{
    unsigned int uctx            = user_context();
    unsigned int sctx            = sys_context();
    bool current_thread          = thread == uctx;
    bool in_system               = current_thread && !sctx;
    const struct thread_tcb *tcb = thread_tcb(thread);
    const uint32_t *rc;

    if (!current_thread)
	uctx = sctx = thread;

    switch (reg) {
    case REG_UZERO ... REG_UT6:
	sctx = uctx;
	reg -= REG_UZERO - REG_ZERO;
	/* fall through */

    case REG_ZERO ... REG_T6:
	rc = gpr_ptr(sctx) + (reg - REG_ZERO);
	*val = *rc;
	return 4;

    case REG_UPC:
	if (in_system) {
	    *val = csrr(mepc) & ~1;
	    return 4;
	}
	/* fall through */

    case REG_PC:
    case REG_DPC:
	if (current_thread)
	    *val = csrr(dpc) & ~1;
	else
	    *val = tcb->mepc & ~1;
	return 4;

    case REG_MSTATUS:
	*val = csrr(mstatus);
	return 4;
    case REG_DCSR:
	*val = get_dcsr();
	return 4;
    case REG_MISA:
	*val = csrr(misa);
	return 4;
    case REG_MIE:
	*val = csrr(mie);
	return 4;
    case REG_MTVEC:
	*val = csrr(mtvec);
	return 4;
    case REG_MSCRATCH:
	*val = csrr(mscratch);
	return 4;
    case REG_MEPC:
	*val = csrr(mepc);
	return 4;
    case REG_MCAUSE:
	*val = csrr(mcause);
	return 4;
    case REG_MIP:
	*val = csrr(mip);
	return 4;
    case REG_USER_CONTEXT:
	*val = uctx;
	return 4;
    case REG_CIE:
	*val = csrr(pa.cie);
	return 4;
    case REG_CYCLE:
	*val = read_timer(cycle);
	return 8;
    case REG_TIME:
	*val = read_timer(time);
	return 8;
    case REG_INSTRET:
	*val = read_timer(instret);
	return 8;
    case REG_MARCHID:
	*val = csrr(marchid);
	return 4;
    case REG_MIMPID:
	*val = csrr(mimpid);
	return 4;
    case REG_MHARTID:
	*val = csrr(mhartid);
	return 4;
    case REG_MVENDORID:
	*val = csrr(mvendorid);
	return 4;
    case REG_SYS_CONTEXT:
	*val = sctx;
	return 4;
    case REG_NCONTEXTS:
	*val = csrr(pa.ncontexts);
	return 4;

    default:
	return 0;
    }
}

/*
 * Returns 0 if unchanged, 1 if changed, -1 on unwritable/error.
 * Note: there are no writable 64-bit registers at the moment.
 */
int gdbstub_set_register(unsigned int reg, unsigned int thread, uint32_t val)
{
    unsigned int uctx            = user_context();
    unsigned int sctx            = sys_context();
    bool current_thread          = thread == uctx;
    bool in_system               = current_thread && !sctx;
    struct thread_tcb *tcb	 = thread_tcb(thread);
    uint32_t *rc;
    uint32_t old;

    if (!current_thread)
	uctx = sctx = thread;

    switch (reg) {
    case REG_URA ... REG_UT6:
	sctx = uctx;
	reg -= REG_UZERO - REG_ZERO;
	/* fall through */

    case REG_RA ... REG_T6:
	rc = gpr_ptr(sctx) + (reg - REG_ZERO);
	old = *rc;
	if (old == val)
	    return 0;
	*rc = val;
	dirty = true;
	return 1;

    case REG_UPC:
	if (in_system) {
	    old = csrr(mepc) & ~1U;
	    csrw(mepc, val);
	    return old != val;
	}
	/* fall through */

    case REG_PC:
    case REG_DPC:
	if (current_thread) {
	    old = csrr(dpc) & ~1U;
	    csrw(dpc, val);
	} else {
	    old = tcb->mepc & ~1U;
	    tcb->mepc = val;
	}
	return old != val;

    case REG_MSTATUS:
	return csrrw(mstatus, val) != val;
    case REG_MIE:
	return csrrw(mie, val) != val;
    case REG_MTVEC:
	return csrrw(mtvec, val) != val;
    case REG_MSCRATCH:
	return csrrw(mscratch, val) != val;
    case REG_MEPC:
	return csrrw(mepc, val) != val;
    case REG_MCAUSE:
	return csrrw(mcause, val) != val;
    case REG_MIP:
	return csrrw(mip, val) != val;
    case REG_USER_CONTEXT:
	if (!current_thread)
	    return val == thread ? 0 : -1;
	if (!user_context_valid(val))
	    return -1;
	return csrrw(pa.user_context, val) != val;
    case REG_CIE:
	return csrrw(pa.cie, val) != val;
    case REG_SYS_CONTEXT:
	if (val == sctx)
	    return 0;
	if (!current_thread) {
	    /* A paused thread is always in user mode */
	    return -1;
	}
	if (val != 0 && val != uctx) {
	    /* Can only change between machine and user */
	    return -1;
	}
	csrc(dcsr, 31 << 21);
	csrs(dcsr, val << 21);
	return 1;
    default:
	return -1;
    }
}

/*
 * Write all registers to a hex data buffer
 */
size_t gdbstub_get_all_registers(char *data, unsigned int thread)
{
    char *p = data;

    for (size_t i = 0; i < GDBSTUB_NREGS; i++) {
	const struct gdbstub_regs *reg = &gdbstub_regs[i];
	uint64_t v;
	if (!gdbstub_get_register(reg->nr, thread, &v))
	    return 0;

	p = gdbstub_hexword(p, v);
	if (reg->flags & RF_64)
	    p = gdbstub_hexword(p, v >> 32);
    }

    return p - data;
}

static bool get_bit(const uint32_t *mask, size_t bit)
{
    return (mask[bit >> 5] >> (bit & 31)) & 1;
}
static void set_bit(uint32_t *mask, size_t bit)
{
    mask[bit >> 5] |= (uint32_t)1 << (bit & 31);
}
#define BITMASK_T(name,size) uint32_t name [((size) + 31) >> 5]

/*
 * Set all registers from a hex buffer, but watch out for aliased registers.
 */
int gdbstub_set_all_registers(const char *data, unsigned int thread)
{
    unsigned int uctx            = user_context();
    unsigned int sctx            = sys_context();
    bool current_thread          = thread == uctx;
    bool in_system               = current_thread && !sctx;
    BITMASK_T(set_mask, GDBSTUB_NREGS) = { };

    if (strlen(data) != GDBSTUB_REGSIZE * 2)
	return -1;
    for (size_t i = 0; i < GDBSTUB_REGSIZE * 2; i += 8) {
	uint32_t val;
	if (gdbstub_parse_word(data + i, &val))
	    return -1;
    }

    for (size_t i = 0; i < GDBSTUB_NREGS; i++) {
	const struct gdbstub_regs *reg = &gdbstub_regs[i];
	if (reg->flags & RF_RO)
	    continue;

	bool skip;
	if (in_system) {
	    switch (i) {
	    case RIX_MEPC:
		skip = get_bit(set_mask, RIX_UPC);
		break;
	    case RIX_DPC:
		skip = get_bit(set_mask, RIX_PC);
		break;
	    default:
		skip = false;
		break;
	    }
	} else {
	    switch (i) {
	    case RIX_URA ... RIX_UPC:
		skip = get_bit(set_mask, i - (RIX_UZERO - RIX_ZERO));
		break;
	    case RIX_DPC:
		skip = get_bit(set_mask, RIX_PC) | get_bit(set_mask, RIX_UPC);
		break;
	    default:
		skip = false;
		break;
	    }
	}

	if (skip)
	    continue;

	uint32_t val;
	if (gdbstub_parse_word(data + (reg->offset << 1), &val))
	    return -1;
	uint64_t old;
	if (!gdbstub_get_register(reg->nr, thread, &old))
	    return -1;
	if (val == old)
	    continue;
	int change = gdbstub_set_register(reg->nr, thread, val);
	if (change < 0)
	    return -1;
	if (change > 0)
	    set_bit(set_mask, i);
    }

    return 0;
}
