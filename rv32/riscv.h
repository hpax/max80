#ifndef RISCV_H
#define RISCV_H 1

#include <myriscv/riscv.h>

/*
 * The RISC-V DWARF register spec defines 4096-8191 for CSRs and
 * 3072-4095 (0xc00-0xfff) for custom extensions.
 *
 * Map the current user context registers 3584+ and custom
 * pseduo-registers to 3840+
 */
#define DWARF_CSR(x)	(4096 + CSR_ ## x)
#define DWARF_PC	64		/* Return address if not in ra */
#define DWARF_UX(x)	(3584 + (x))	/* 0xe00 */
#define DWARF_UPC	DWARF_UX(DWARF_PC)

/* 64-bit aliases for the counter registers */
#define DWARF_CTR(x)	(3840 + (x))	/* 0xf00 */
#define DWARF_CYCLE64	DWARF_CTR(0)
#define DWARF_TIME64	DWARF_CTR(1)
#define DWARF_INSTRET64	DWARF_CTR(2)

#ifndef __ASSEMBLER__

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <myriscv/myriscv.h>
#include <myriscv/lrsc.h>
#include <myriscv/time.h>

#define __preserve_none	__attribute__((__preserve_none__))
#define __preserve_most	__attribute__((__preserve_most__))
#define __preserve_all	__attribute__((__preserve_all__))

static inline void fence(void)
{
    asm volatile("fence" : : : "memory");
}
static inline void fence_i(void)
{
    asm volatile("fence.i" : : : "memory");
}

static inline void cbo_inval(void *p)
{
    asm volatile("pa.cbo.inval %0" : "+m" (*(uint32_t *)p));
}
static inline void cbo_clean(void *p)
{
    asm volatile("pa.cbo.clean %0" : "+m" (*(uint32_t *)p));
}
static inline void cbo_flush(void *p)
{
    asm volatile("pa.cbo.flush %0" : "+m" (*(uint32_t *)p));
}

#define ctrap(x) __riscv_pa_trapn(x)

#define csrr(csr)						\
    ({								\
	size_t __oval;						\
	asm volatile("csrr %0, " #csr : "=r" (__oval));		\
	__oval;							\
    })

#define csrw(csr, val)						\
    ({								\
	const size_t __nval = (val);				\
	asm volatile("csrw " #csr ", %0" : : "Kr" (__nval)	\
		     : "memory");				\
    })
#define csrrw(csr, val)						\
    ({								\
	const size_t __nval = (val);				\
	size_t __oval;						\
	asm volatile("csrrw %0, " #csr ", %1"			\
		     : "=r" (__oval) : "Kr" (__nval)		\
		     : "memory");				\
	__oval;							\
    })

#define csrc(csr, val)						\
    ({								\
	const size_t __nval = (val);				\
	asm volatile("csrc " #csr ", %0" : : "Kr" (__nval)	\
		     : "memory");				\
    })
#define csrrc(csr, val)						\
    ({								\
	const size_t __nval = (val);				\
	size_t __oval;						\
	asm volatile("csrrc %0, " #csr ", %1"			\
		     : "=r" (__oval) : "Kr" (__nval)		\
		     : "memory");				\
	__oval;							\
    })

#define csrs(csr, val)						\
    ({								\
	const size_t __nval = (val);				\
	asm volatile("csrs " #csr ", %0" : : "Kr" (__nval)	\
		     : "memory");				\
    })
#define csrrs(csr, val)						\
    ({								\
	const size_t __nval = (val);				\
	size_t __oval;						\
	asm volatile("csrrs %0, " #csr ", %1"			\
		     : "=r" (__oval)				\
		     : "Kr" (__nval)				\
		     : "memory");				\
	__oval;							\
    })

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

#endif
#endif
