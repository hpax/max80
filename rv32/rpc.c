#include "common.h"
#include "io.h"
#include "rpc.h"
#include "esplink.h"
#include "fatfs.h"
#include "diskio.h"
#include "services.h"
#include "timer.h"
#include "thread.h"
#include <string.h>

static volatile __esplink struct esplink_rpc_desc rpc_desc;
static volatile __esplink struct esplink_rpc_control rpc_control;
static volatile __esplink struct esplink_rpc_request rpc_request;
static volatile __esplink struct esplink_rpc_response rpc_response;
static __esplink uint8_t rpc_payload[EL_RPC_MAX_DATA] __aligned(4);

enum handle_type { HANDLE_FREE, HANDLE_FILE, HANDLE_DIR };
struct rpc_handle {
    uint32_t token;
    uint32_t flags;
    enum handle_type type;
    union {
	FIL file;
	struct {
	    DIR dir;
	    FILINFO info;
	    bool pending;
	    bool eof;
	} directory;
    };
};
static struct rpc_handle handles[EL_RPC_HANDLES];
static uint32_t handle_serial, last_sequence;
static bool started, stopping;
static notifier_t stopped;

static uint32_t next_sequence(uint32_t sequence)
{
    return sequence == UINT32_MAX ? 1 : sequence + 1;
}

static void result_fs(struct esplink_rpc_response *rsp, FRESULT fr)
{
    rsp->detail = fr;
    switch (fr) {
    case FR_OK: rsp->status = EL_RPC_OK; break;
    case FR_NOT_READY: case FR_NOT_ENABLED:
	rsp->status = EL_RPC_NO_MEDIA; break;
    case FR_INVALID_OBJECT: rsp->status = EL_RPC_BAD_HANDLE; break;
    case FR_NO_FILE: case FR_NO_PATH:
	rsp->status = EL_RPC_NOT_FOUND; break;
    case FR_LOCKED: case FR_TIMEOUT: rsp->status = EL_RPC_BUSY; break;
    case FR_TOO_MANY_OPEN_FILES: rsp->status = EL_RPC_NO_HANDLES; break;
    case FR_DENIED: case FR_WRITE_PROTECTED:
	rsp->status = EL_RPC_DENIED; break;
    case FR_INVALID_NAME: case FR_INVALID_PARAMETER:
	rsp->status = EL_RPC_BAD_REQUEST; break;
    case FR_NOT_ENOUGH_CORE: rsp->status = EL_RPC_NO_MEMORY; break;
    case FR_EXIST: rsp->status = EL_RPC_EXISTS; break;
    default: rsp->status = EL_RPC_IO; break;
    }
}

static FRESULT sync_file(FIL *file)
{
    FRESULT fr = f_sync(file);
    /* FatFs clears its modified flag even when the final disk sync fails. */
    if (fr == FR_OK && disk_ioctl(0, CTRL_SYNC, NULL) != RES_OK)
	fr = FR_DISK_ERR;
    return fr;
}

static FRESULT close_handle(struct rpc_handle *h)
{
    if (!ff_mutex_take(0))
	return FR_TIMEOUT;
    FRESULT fr;
    if (h->type == HANDLE_FILE) {
	fr = sync_file(&h->file);
	if (fr == FR_OK)
	    fr = f_close(&h->file);
    } else {
	fr = f_closedir(&h->directory.dir);
    }
    ff_mutex_give(0);
    if (fr == FR_OK || fr == FR_INVALID_OBJECT)
	h->type = HANDLE_FREE;
    return fr;
}

static bool close_handles(void)
{
    bool ok = true;
    for (unsigned int i = 0; i < EL_RPC_HANDLES; i++) {
	if (handles[i].type != HANDLE_FREE) {
	    close_handle(&handles[i]);
	    if (handles[i].type != HANDLE_FREE)
		ok = false;
	}
    }
    return ok;
}

static struct rpc_handle *new_handle(void)
{
    for (unsigned int i = 0; i < EL_RPC_HANDLES; i++) {
	struct rpc_handle *h = &handles[i];
	if (h->type == HANDLE_FREE) {
	    memset(h, 0, sizeof *h);
	    handle_serial = (handle_serial + 1) & 0x0fffffff;
	    if (!handle_serial)
		handle_serial = 1;
	    h->token = (handle_serial << 4) | i;
	    return h;
	}
    }
    return NULL;
}

static struct rpc_handle *get_handle(uint32_t token, enum handle_type type)
{
    unsigned int index = token & 15;
    if (index >= EL_RPC_HANDLES || handles[index].type != type ||
	handles[index].token != token)
	return NULL;
    return &handles[index];
}

static bool valid_path(uint32_t length)
{
    return length && rpc_payload[length - 1] == 0 &&
	!memchr(rpc_payload, 0, length - 1);
}

static void file_info(struct esplink_rpc_response *rsp, const FILINFO *info)
{
    rsp->result[0] = (uint32_t)info->fsize;
    rsp->result[1] = (uint64_t)info->fsize >> 32;
    rsp->result[2] = ((uint32_t)info->fdate << 16) | info->ftime;
    rsp->result[3] = info->fattrib;
}

static void read_directory(struct rpc_handle *h, uint32_t capacity,
			   struct esplink_rpc_response *rsp)
{
    while (!h->directory.eof) {
	if (!h->directory.pending) {
	    FRESULT fr = f_readdir(&h->directory.dir, &h->directory.info);
	    if (fr != FR_OK) {
		result_fs(rsp, fr);
		return;
	    }
	    if (!h->directory.info.fname[0]) {
		h->directory.eof = true;
		break;
	    }
	    h->directory.pending = true;
	}
	const FILINFO *info = &h->directory.info;
	uint32_t length = strlen(info->fname);
	uint32_t size = align_up(sizeof(struct esplink_rpc_dirent) + length, 4);
	if (size > capacity - rsp->length) {
	    if (!rsp->length) {
		rsp->status = EL_RPC_TOO_SMALL;
		rsp->result[2] = size;
	    }
	    break;
	}
	struct esplink_rpc_dirent entry = {
	    .length = size, .name_length = length,
	    .attributes = info->fattrib,
	    .time = ((uint32_t)info->fdate << 16) | info->ftime,
	    .size_low = (uint32_t)info->fsize,
	    .size_high = (uint64_t)info->fsize >> 32
	};
	uint8_t *p = rpc_payload + rsp->length;
	memset(p, 0, size);
	memcpy(p, &entry, sizeof entry);
	memcpy(p + sizeof entry, info->fname, length);
	rsp->length += size;
	rsp->result[0]++;
	h->directory.pending = false;
    }
    rsp->result[1] = h->directory.eof;
}

static bool reset_done(struct timer_data *timer)
{
    notifier_send(timer->pvt, 1);
    return false;
}

static void reset_abc(void)
{
    notifier_t done = NOTIFIER_INIT;
    irqmask_t mask = disable_irqs();
    ABC_BUSCTL |= ABC_BUSCTL_RESET;
    set_irqs(mask);
    struct timer_data timer = {
	.when = timer_now() + (TIMER_HZ + 49) / 50,
	.what = reset_done, .pvt = &done
    };
    add_timer(&timer);
    notifier_wait(&done, 1, 1);
    delete_timer(&timer);
    mask = disable_irqs();
    ABC_BUSCTL &= ~ABC_BUSCTL_RESET;
    set_irqs(mask);
}

static void dispatch(const struct esplink_rpc_request *req,
		     struct esplink_rpc_response *rsp)
{
    struct rpc_handle *h;
    FRESULT fr;
    switch (req->opcode) {
    case EL_RPC_OPEN:
    case EL_RPC_OPENDIR:
	if (!valid_path(req->length))
	    break;
	if (req->opcode == EL_RPC_OPEN) {
	    uint32_t flags = req->arg[0], create = flags & 28;
	    if ((flags & ~EL_RPC_OPEN_MASK) || !(flags & 3) ||
		(create && (create & (create - 1))) ||
		(create && !(flags & EL_RPC_OPEN_WRITE)))
		break;
	}
	h = new_handle();
	if (!h) {
	    rsp->status = EL_RPC_NO_HANDLES;
	    return;
	}
	if (req->opcode == EL_RPC_OPEN) {
	    fr = f_open(&h->file, (char *)rpc_payload, req->arg[0]);
	    if (fr == FR_OK) {
		h->type = HANDLE_FILE;
		h->flags = req->arg[0];
	    }
	} else {
	    fr = f_opendir(&h->directory.dir, (char *)rpc_payload);
	    if (fr == FR_OK)
		h->type = HANDLE_DIR;
	}
	result_fs(rsp, fr);
	if (fr == FR_OK)
	    rsp->result[0] = h->token;
	return;
    case EL_RPC_STAT:
	if (valid_path(req->length)) {
	    FILINFO info;
	    fr = f_stat((char *)rpc_payload, &info);
	    result_fs(rsp, fr);
	    if (fr == FR_OK)
		file_info(rsp, &info);
	    return;
	}
	break;
    case EL_RPC_READ:
    case EL_RPC_WRITE:
	h = get_handle(req->arg[0], HANDLE_FILE);
	if (!h) {
	    rsp->status = EL_RPC_BAD_HANDLE;
	    return;
	}
	if ((req->opcode == EL_RPC_READ &&
	     (req->length || req->arg[3] > req->max_output)) ||
	    (req->opcode == EL_RPC_WRITE && req->arg[3] != req->length))
	    break;
	uint32_t permission = req->opcode == EL_RPC_READ ?
	    EL_RPC_OPEN_READ : EL_RPC_OPEN_WRITE;
	if (!(h->flags & permission)) {
	    rsp->status = EL_RPC_DENIED;
	    return;
	}
	uint64_t offset = req->arg[1] | ((uint64_t)req->arg[2] << 32);
	if (offset > UINT64_MAX - req->arg[3])
	    break;
	fr = f_lseek(&h->file, f_tell(&h->file));
	if (fr != FR_OK) {
	    result_fs(rsp, fr);
	    return;
	}
	if (h->file.obj.fs->fs_type != FS_EXFAT && offset > UINT32_MAX)
	    break;
	if (req->opcode == EL_RPC_READ && offset >= f_size(&h->file)) {
	    rsp->result[1] = 1;
	    return;
	}
	if (!req->arg[3])
	    return;
	fr = f_lseek(&h->file, offset);
	if (fr == FR_OK && f_tell(&h->file) != offset) {
	    rsp->status = req->opcode == EL_RPC_WRITE ?
		EL_RPC_NO_SPACE : EL_RPC_IO;
	    return;
	}
	UINT count = 0;
	if (fr == FR_OK) {
	    fr = req->opcode == EL_RPC_READ ?
		f_read(&h->file, rpc_payload, req->arg[3], &count) :
		f_write(&h->file, rpc_payload, req->length, &count);
	}
	result_fs(rsp, fr);
	rsp->result[0] = count;
	if (req->opcode == EL_RPC_READ) {
	    rsp->length = count;
	    rsp->result[1] = f_eof(&h->file);
	} else if (fr == FR_OK && count != req->length) {
	    rsp->status = EL_RPC_NO_SPACE;
	}
	return;
    case EL_RPC_SYNC:
    case EL_RPC_CLOSE:
    case EL_RPC_READDIR:
    case EL_RPC_CLOSEDIR:
	if (req->length)
	    break;
	enum handle_type type = req->opcode == EL_RPC_READDIR ||
	    req->opcode == EL_RPC_CLOSEDIR ? HANDLE_DIR : HANDLE_FILE;
	h = get_handle(req->arg[0], type);
	if (!h) {
	    rsp->status = EL_RPC_BAD_HANDLE;
	    return;
	}
	if (req->opcode == EL_RPC_READDIR)
	    read_directory(h, req->max_output, rsp);
	else
	    result_fs(rsp, req->opcode == EL_RPC_SYNC ?
		      sync_file(&h->file) : close_handle(h));
	return;
    case EL_RPC_ABC_RESET:
	if (req->length)
	    break;
	reset_abc();
	return;
    default:
	rsp->status = EL_RPC_UNSUPPORTED;
	return;
    }
    rsp->status = EL_RPC_BAD_REQUEST;
}

static void publish(struct esplink_rpc_response *rsp)
{
    memcpy((void *)&rpc_response, rsp, sizeof *rsp - sizeof rsp->sequence);
    __riscv_fence();
    rpc_response.sequence = rsp->sequence;
    __riscv_fence();
    ESP_SPI_IRQ_SET = 1U << EL_UIRQ_RPC;
}

uint32_t rpc_init(void)
{
    rpc_desc = (struct esplink_rpc_desc) {
	.version = EL_RPC_VERSION, .max_data = sizeof rpc_payload,
	.control = (uintptr_t)&rpc_control,
	.request = (uintptr_t)&rpc_request,
	.response = (uintptr_t)&rpc_response,
	.payload = (uintptr_t)rpc_payload
    };
    rpc_control.session = 0;
    memset((void *)&rpc_request, 0, sizeof rpc_request);
    memset((void *)&rpc_response, 0, sizeof rpc_response);
    return (uintptr_t)&rpc_desc;
}

void rpc_start(void)
{
    started = true;
}

void rpc_process(void)
{
    if (stopping) {
	close_handles();
	__riscv_fence();
	struct esplink_rpc_request req;
	memcpy(&req, (const void *)&rpc_request, sizeof req);
	if (req.sequence && req.sequence != last_sequence &&
	    req.session == rpc_desc.session) {
	    struct esplink_rpc_response rsp = {
		.session = req.session, .sequence = req.sequence,
		.status = EL_RPC_STOPPED
	    };
	    last_sequence = req.sequence;
	    publish(&rsp);
	}
	notifier_send(&stopped, 1);
	return;
    }
    __riscv_fence();
    uint32_t session = rpc_control.session;
    if (!session)
	return;
    if (session != rpc_desc.session) {
	/* Do not grant payload ownership if flushing an old handle fails. */
	if (!close_handles())
	    return;
	struct esplink_rpc_response rsp = { .session = session };
	publish(&rsp);
	last_sequence = 0;
	__riscv_fence();
	rpc_desc.session = session;
	__riscv_fence();
	ESP_SPI_IRQ_SET = 1U << EL_UIRQ_RPC;
	return;
    }
    uint32_t sequence = rpc_request.sequence;
    __riscv_fence();
    struct esplink_rpc_request req;
    memcpy(&req, (const void *)&rpc_request, sizeof req);
    if (!sequence || sequence != req.sequence || req.session != session ||
	sequence == last_sequence)
	return;
    struct esplink_rpc_response rsp = {
	.session = session, .sequence = sequence
    };
    if (sequence != next_sequence(last_sequence)) {
	rsp.status = EL_RPC_BAD_REQUEST;
    } else {
	last_sequence = sequence;
	if (req.length > sizeof rpc_payload || req.max_output > sizeof rpc_payload)
	    rsp.status = EL_RPC_BAD_REQUEST;
	else if (req.opcode >= EL_RPC_OPEN && req.opcode <= EL_RPC_CLOSEDIR) {
	    /* Protect FIL/DIR metadata and multi-call operations from remounts. */
	    if (ff_mutex_take(0)) {
		dispatch(&req, &rsp);
		ff_mutex_give(0);
	    } else {
		result_fs(&rsp, FR_TIMEOUT);
	    }
	} else {
	    dispatch(&req, &rsp);
	}
    }
    publish(&rsp);
    __riscv_fence();
    if (rpc_control.session != session)
	maintenance_request(MAINTENANCE_RPC);
}

void rpc_shutdown(void)
{
    stopping = true;
    if (!started)
	return;
    if (this_context() == MAINTENANCE_THREAD) {
	close_handles();
	notifier_send(&stopped, 1);
	return;
    }
    maintenance_request(MAINTENANCE_RPC);
    notifier_wait(&stopped, 0, 1);
}
