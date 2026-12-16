/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "gdbstub.h"
#include "gdbstub_arch.h"

uint32_t _gdbstub_read_csr(unsigned int csr)
{
    return __gdbstub_read_csr(csr);
}

uint32_t _gdbstub_write_csr(unsigned int csr, uint32_t value)
{
    return __gdbstub_write_csr(csr, value);
}
