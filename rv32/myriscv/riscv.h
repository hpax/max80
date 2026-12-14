#ifndef _MYRISCV_RISCV_H
#define _MYRISCV_RISCV_H 1

#define BRANCHI                  107
#define BRANCH_PN                 71
#define BRANCH_PT                 67
#define JT                       119
#define LAI0                      75
#define LAI1                      79
#define MCAUSE_IRQ               0x80000000
#define MCAUSE_MASK              0x8000003f
#define OPX                       43
#define OPX_IMM                   11
#define TRAPC                    123
#define TRAPC_IMM                 91

/* --- enum op_t --- */

#define LOAD                     0x03
#define LOAD_FP                  0x07
#define CUSTOM0                  0x0b
#define MISC_MEM                 0x0f
#define OP_IMM                   0x13
#define AUIPC                    0x17
#define OP_IMM32                 0x1b
#define LONG0                    0x1f
#define STORE                    0x23
#define STORE_FP                 0x27
#define CUSTOM1                  0x2b
#define AMO                      0x2f
#define OP                       0x33
#define LUI                      0x37
#define OP32                     0x3b
#define LONG1                    0x3f
#define MADD                     0x43
#define MSUB                     0x47
#define NMADD                    0x4b
#define NMSUB                    0x4f
#define OP_FP                    0x53
#define RESV25                   0x57
#define CUSTOM2                  0x5b
#define LONG2                    0x5f
#define BRANCH                   0x63
#define JALR                     0x67
#define RESV32                   0x6b
#define JAL                      0x6f
#define SYSTEM                   0x73
#define RESV35                   0x77
#define CUSTOM3                  0x7b
#define LONG3                    0x7f

/* --- enum cond_t --- */

#define COND_EQ                  0x0
#define COND_NE                  0x1
#define COND_AEQZ                0x2
#define COND_ANEZ                0x3
#define COND_LT                  0x4
#define COND_GE                  0x5
#define COND_LTU                 0x6
#define COND_GEU                 0x7

/* --- enum aluop_t --- */

#define ALU_ADD                  0x0
#define ALU_SLL                  0x1
#define ALU_SLT                  0x2
#define ALU_SLTU                 0x3
#define ALU_XOR                  0x4
#define ALU_SRL                  0x5
#define ALU_OR                   0x6
#define ALU_AND                  0x7

/* --- enum csr_t --- */

#define CSR_CYCLE                0xc00
#define CSR_CYCLEH               0xc80
#define CSR_TIME                 0xc01
#define CSR_TIMEH                0xc81
#define CSR_INSTRET              0xc02
#define CSR_INSTRETH             0xc82
#define CSR_SEED                 0x015
#define CSR_MVENDORID            0xf11
#define CSR_MARCHID              0xf12
#define CSR_MIMPID               0xf13
#define CSR_MHARTID              0xf14
#define CSR_MSTATUS              0x300
#define CSR_MISA                 0x301
#define CSR_MIE                  0x304
#define CSR_MTVEC                0x305
#define CSR_MSTATUSH             0x310
#define CSR_MSCRATCH             0x340
#define CSR_MEPC                 0x341
#define CSR_MCAUSE               0x342
#define CSR_MTVAL                0x343
#define CSR_MIP                  0x344
#define CSR_MTINST               0x34a
#define CSR_MENVCFG              0x30a
#define CSR_MENVCFGH             0x31a
#define CSR_MCYCLE               0xb00
#define CSR_MINSTRET             0xb02
#define CSR_MCYCLEH              0xb80
#define CSR_MINSTRETH            0xb82
#define CSR_TSELECT              0x7a0
#define CSR_TDATA1               0x7a1
#define CSR_TDATA2               0x7a2
#define CSR_TDATA3               0x7a3
#define CSR_MCONTEXT             0x7a8
#define CSR_DCSR                 0x7b0
#define CSR_DPC                  0x7b1
#define CSR_DSCRATCH0            0x7b2
#define CSR_DSCRATCH1            0x7b3
#define CSR_USER_CONTEXT         0x7f0
#define CSR_MEINFO               0x7f1
#define CSR_CIE                  0x7f2
#define CSR_WAITFOR              0x7f3
#define CSR_SYS_CONTEXT          0xff4
#define CSR_NCONTEXTS            0xff5

/* --- enum dcsr_cause_t --- */

#define DCAUSE_NONE              0x0
#define DCAUSE_EBREAK            0x1
#define DCAUSE_TRIGGER           0x2
#define DCAUSE_HALTREQ           0x3
#define DCAUSE_STEP              0x4
#define DCAUSE_RESETHALTREQ      0x5
#define DCAUSE_GROUP             0x6
#define DCAUSE_OTHER             0x7

/* --- enum mcause_t --- */

#define MCAUSE_BADPC             0x00
#define MCAUSE_IBUSERR           0x01
#define MCAUSE_BADINSN           0x02
#define MCAUSE_BREAK             0x03
#define MCAUSE_LALIGN            0x04
#define MCAUSE_LBUSERR           0x05
#define MCAUSE_SALIGN            0x06
#define MCAUSE_SBUSERR           0x07
#define MCAUSE_ECALLU            0x08
#define MCAUSE_ECALLS            0x09
#define MCAUSE_ECALLM            0x0b
#define MCAUSE_IPAGE             0x0c
#define MCAUSE_LPAGE             0x0d
#define MCAUSE_SPAGE             0x0f
#define MCAUSE_DOUBLE            0x10
#define MCAUSE_SWCHK             0x12
#define MCAUSE_HWERR             0x13
#define MCAUSE_HALTREQ           0x1b
#define MCAUSE_STEP              0x1c
#define MCAUSE_CTRAP             0x20

#endif // _MYRISCV_RISCV_H
