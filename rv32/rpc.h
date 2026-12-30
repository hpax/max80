#ifndef RV32_RPC_H
#define RV32_RPC_H

#include "esprpc.h"

uint32_t rpc_init(void);
void rpc_start(void);
void rpc_process(void);
void rpc_shutdown(void);

#endif
