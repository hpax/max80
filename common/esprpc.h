#ifndef ESPRPC_H
#define ESPRPC_H

#include <stdint.h>

#define EL_RPC_VERSION 1
#define EL_RPC_MAX_DATA 16384
#define EL_RPC_HANDLES 12

/*
 * Little-endian, fixed-width wire records. Addresses are RV32 SDRAM
 * addresses, never caller-supplied pointers. Sequence numbers are nonzero,
 * increment modulo 2^32 with zero skipped, and are published last.
 *
 * ESP owns control/request; RV32 owns descriptor/response. Changing the
 * control session does not authorize payload reuse: RV32 must first finish
 * old work and close old handles, then acknowledge it in descriptor.session.
 * A new session starts with sequence 1 and invalidates all previous handles.
 *
 * After request publication RV32 owns the payload until a matching response
 * is published. ESP then owns it until publishing another request. Duplicate
 * doorbells do not repeat operations. Lost transport/timeout does not justify
 * retrying a modifying operation; establish a new session before buffer reuse.
 */
struct esplink_rpc_desc {
    uint32_t version;
    uint32_t max_data;
    uint32_t control;
    uint32_t request;
    uint32_t response;
    uint32_t payload;
    uint32_t session;		/* Published after old work/handles are drained */
};

struct esplink_rpc_control {
    uint32_t session;
};

struct esplink_rpc_request {
    uint32_t session;
    uint32_t opcode;
    uint32_t length;
    uint32_t max_output;
    uint32_t arg[4];
    uint32_t sequence;
};

struct esplink_rpc_response {
    uint32_t session;
    uint32_t status;
    uint32_t detail;		/* FatFs FRESULT, where applicable */
    uint32_t length;
    uint32_t result[4];
    uint32_t sequence;
};

enum esplink_rpc_opcode {
    EL_RPC_OPEN = 1,		/* path; arg[0]=flags; result[0]=handle */
    EL_RPC_READ,			/* handle, offset lo/hi, count; output=file data */
    EL_RPC_WRITE,		/* handle, offset lo/hi, length; input=file data */
    EL_RPC_SYNC,			/* arg[0]=handle */
    EL_RPC_CLOSE,		/* arg[0]=handle */
    EL_RPC_STAT,			/* path; result=size lo/hi, FAT time, attributes */
    EL_RPC_OPENDIR,		/* path; result[0]=handle */
    EL_RPC_READDIR,		/* arg[0]=handle; output=directory records */
    EL_RPC_CLOSEDIR,		/* arg[0]=handle */
    EL_RPC_ABC_RESET		/* Pulse ABC reset >=20 ms; preserve other bits */
};

enum esplink_rpc_status {
    EL_RPC_OK,
    EL_RPC_BAD_REQUEST,
    EL_RPC_UNSUPPORTED,
    EL_RPC_BAD_HANDLE,
    EL_RPC_NO_HANDLES,
    EL_RPC_NO_MEDIA,
    EL_RPC_BUSY,
    EL_RPC_IO,
    EL_RPC_NOT_FOUND,
    EL_RPC_DENIED,
    EL_RPC_NO_SPACE,
    EL_RPC_TOO_SMALL,
    EL_RPC_STOPPED,
    EL_RPC_NO_MEMORY,
    EL_RPC_EXISTS
};

#define EL_RPC_OPEN_READ 1
#define EL_RPC_OPEN_WRITE 2
#define EL_RPC_CREATE_NEW 4
#define EL_RPC_CREATE_ALWAYS 8
#define EL_RPC_OPEN_ALWAYS 16
#define EL_RPC_OPEN_MASK 31

/*
 * READ/WRITE return actual count in result[0]; READ result[1] indicates EOF.
 * WRITE is buffered; successful SYNC/CLOSE are flushing boundaries.
 * Paths are a single NUL-terminated UTF-8 string, with length including NUL.
 *
 * READDIR returns packed, 4-byte-aligned records followed by UTF-8 names,
 * without NUL, with zero padding. result[0]=entry count, result[1]=EOF.
 * TOO_SMALL sets result[2] to the needed record size without losing the entry.
 */
struct esplink_rpc_dirent {
    uint32_t length;
    uint32_t name_length;
    uint32_t attributes;
    uint32_t time;
    uint32_t size_low;
    uint32_t size_high;
};

#ifdef __cplusplus
#define EL_RPC_ASSERT static_assert
#else
#define EL_RPC_ASSERT _Static_assert
#endif
EL_RPC_ASSERT(sizeof(struct esplink_rpc_desc) == 28, "RPC descriptor ABI");
EL_RPC_ASSERT(sizeof(struct esplink_rpc_request) == 36, "RPC request ABI");
EL_RPC_ASSERT(sizeof(struct esplink_rpc_response) == 36, "RPC response ABI");
EL_RPC_ASSERT(sizeof(struct esplink_rpc_dirent) == 24, "RPC directory ABI");
#undef EL_RPC_ASSERT

#endif
