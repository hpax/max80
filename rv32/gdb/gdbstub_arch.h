/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#ifndef MYRISCV_GDBSTUB_ARCH_H
#define MYRISCV_GDBSTUB_ARCH_H

#include <stdint.h>

void debug_rdregs(uint32_t regs[32], unsigned int context);
void debug_wrregs(const uint32_t regs[32], unsigned int context);

#endif
