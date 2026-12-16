/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#ifndef MYRISCV_GDBSTUB_ARCH_H
#define MYRISCV_GDBSTUB_ARCH_H

#include <stdint.h>

void debug_rdregs(uint32_t regs[32], unsigned int context);
void debug_wrregs(const uint32_t regs[32], unsigned int context);

static inline uint32_t __gdbstub_read_csr(unsigned int csr)
{
    uint32_t value = 0;
    switch (csr) {
#define CSR(name, number, writable)				\
	case number:						\
	    __asm__ volatile ("csrr %0, %1"			\
			      : "=r" (value)			\
			      : "i" (number));			\
	    break;
#include "csrs.inc"
#undef CSR
    default:
	break;
    }
    return value;
}
uint32_t _gdbstub_read_csr(unsigned int csr);

static inline uint32_t gdbstub_read_csr(unsigned int csr)
{
    if (__builtin_constant_p(csr))
	return __gdbstub_read_csr(csr);
    else
	return _gdbstub_read_csr(csr);
}

static inline uint32_t __gdbstub_write_csr(unsigned int csr, uint32_t value)
{
    switch (csr) {
#define CSR_WRITE_0(number)
#define CSR_WRITE_1(number)					\
	case number:						\
	    __asm__ volatile ("csrrw %0, %2, %1"		\
			      : "=r" (value)			\
			      : "r" (value), "i" (number)	\
			      : "memory");			\
	    break;
#define CSR(name, number, writable) CSR_WRITE_##writable(number)
#include "csrs.inc"
#undef CSR
#undef CSR_WRITE_1
#undef CSR_WRITE_0
    default:					\
	value = 0;
	break;
    }

    return value;
}
uint32_t _gdbstub_write_csr(unsigned int csr, uint32_t value);

static inline uint32_t gdbstub_write_csr(unsigned int csr, uint32_t value)
{
    if (__builtin_constant_p(csr))
	return __gdbstub_write_csr(csr, value);
    else
	return _gdbstub_write_csr(csr, value);
}

#endif
