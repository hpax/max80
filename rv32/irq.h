#ifndef IRQ_H
#define IRQ_H

#include "compiler.h"
#include "iodevs.h"		/* For _IRQ constants */

/*
 * The preserve_none calling convention for RISC-V is still experimental,
 * so these registers might change.
 *
 * The current preserve_none convention does, in fact, preserve:
 * sp, gp, tp, ra, s0, s1 (with ra used for the return), and
 * {s2-s11, a0-a7} are used as argument registers, but return values
 * still use a0/a1.
 *
 * This still allows the IRQ dispatch framework to cache (up to) 2
 * values to reduce latency.
 */

#define R_IRQ_TABLE		s0
#define R_IRQ_EVENT		s2
#define R_IRQ_USER_CONTEXT	s3

#ifndef __ASSEMBLER__

#define IRQHANDLER_DEF(n)					\
    __attribute__((preserve_none)) void				\
    n (unsigned int vector __unused, unsigned int task __unused)

typedef IRQHANDLER_DEF((*irqhandler_t));
extern irqhandler_t __trap_handler_table[];

static inline irqhandler_t
set_trap_handler(int trap, irqhandler_t handler)
{
    irqhandler_t oldhandler = __trap_handler_table[trap];
    __trap_handler_table[trap] = handler;
    return oldhandler;
}
static inline irqhandler_t
get_trap_handler(int trap)
{
    return __trap_handler_table[trap];
}
static inline irqhandler_t
set_irq_handler(int irq, irqhandler_t handler)
{
    return set_trap_handler(-irq, handler);
}
static inline irqhandler_t
get_irq_handler(int irq)
{
    return get_trap_handler(-irq);
}

#define IRQHANDLER_DECL(x,n) IRQHANDLER_DEF(irqhandler_##x##_##n)

#define IRQHANDLER(x,n)				\
    IRQHANDLER_DECL(x,n);			\
    __hot __text_hot IRQHANDLER_DECL(x,n)

IRQHANDLER_DECL(spurious,0);

typedef unsigned int irqmask_t;

/* Read and set the MIE register */
static inline irqmask_t set_irqs(irqmask_t mask)
{
    asm volatile("csrrw %0, mie, %1"
		 : "=r" (mask)
		 : "r" (mask)
		 : "memory");
    return mask;
}

static inline irqmask_t mask_irqs(irqmask_t mask)
{
    asm volatile("csrrc %0, mie, %1"
		 : "=r" (mask)
		 : "r" (mask)
		 : "memory");
    return mask;
}

static inline irqmask_t mask_irq(unsigned int vector)
{
    return mask_irqs(1U << vector);
}

static inline irqmask_t unmask_irqs(irqmask_t mask)
{
    asm volatile("csrrs %0, mie, %1"
		 : "=r" (mask)
		 : "r" (mask)
		 : "memory");
    return mask;
}

static inline irqmask_t unmask_irq(unsigned int vector)
{
    return unmask_irqs(1U << vector);
}

static inline irqmask_t irqmask(void)
{
    irqmask_t mask;
    asm volatile("csrr %0, mie"
		 : "=r" (mask));
    return mask;
}

/* Restore specific interrupts */
static inline irqmask_t restore_irqs(irqmask_t mask, irqmask_t setmask)
{
    const irqmask_t smask =  mask & setmask;
    const irqmask_t cmask = ~mask & setmask;

    if (__builtin_constant_p(setmask)) {
	if (setmask == (irqmask_t)-1)
	    return set_irqs(mask);
	else if (!setmask)
	    return irqmask();
    }

    if (__builtin_constant_p(smask) && !smask)
	return mask_irqs(cmask);

    if (__builtin_constant_p(cmask) && !cmask)
	return unmask_irqs(smask);

    asm volatile("csrrc %0, mie, %1 ; csrrs zero, mie, %2"
		 : "=&r" (mask)
		 : "r" (cmask), "r" (smask)
		 : "memory");
    return mask;
}

/* Restore only one specific interrupt to the value in "mask" */
static inline irqmask_t restore_irq(irqmask_t mask, unsigned int vector)
{
    return restore_irqs(mask, 1U << vector);
}

/* Disable IRQs except fatal system errors (to facilitate debugging) */
static inline irqmask_t disable_irqs(void)
{
    return set_irqs(0);
}

static inline irqmask_t pa_wfi(unsigned int mask)
{
    asm volatile("pa.wfi %0, %1"
		 : "=r" (mask)
		 : "r" (mask)
		 : "memory");
    return mask;
}

/* Wait for a specific interrupt vector (enabled or not) */
static inline irqmask_t waitfor(unsigned int vector)
{
    const irqmask_t mask = 1U << vector;
    return pa_wfi(~mask);
}

/* Wait for any *enabled* interrupt */
static inline irqmask_t wait_for_irq(void)
{
    const irqmask_t mask = irqmask();
    return pa_wfi(~mask);
}

/* Debug support functions to get a context register frame */
void debug_rdregs(uint32_t regs[32], unsigned int context);
void debug_wrregs(const uint32_t regs[32], unsigned int context);

#endif /* __ASSEMBLER__ */

#endif /* IRQ_H */
