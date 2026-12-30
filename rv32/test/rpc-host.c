#include "esplink.h"
#define __esplink
#define __aligned(x) __attribute__((aligned(x)))
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#define NOTIFIER_INIT ((notifier_t){0})
#define MAINTENANCE_RPC 4
#define MAINTENANCE_THREAD 7
#define Min min
#define Max(a,b) ({ __typeof__((a)*(b)) _a = (a), _b = (b); \
		   _a > _b ? _a : _b; })
#define __riscv_fence() __atomic_thread_fence(__ATOMIC_SEQ_CST)
static unsigned int this_context(void) { return context; }
static uint32_t ESP_SPI_IRQ_SET, ABC_BUSCTL;
#define ABC_BUSCTL_RESET 8

static pthread_mutex_t work_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t work_changed = PTHREAD_COND_INITIALIZER;
static bool work_pending, worker_stop;
static bool hold_dispatch, dispatch_entered, dispatch_release;
static unsigned int executions[EL_RPC_ABC_RESET + 1];
static void maintenance_request(unsigned int events)
{
    assert(events == MAINTENANCE_RPC);
    pthread_mutex_lock(&work_lock);
    work_pending = true;
    pthread_cond_broadcast(&work_changed);
    pthread_mutex_unlock(&work_lock);
}
static void observe_dispatch(const struct esplink_rpc_request *request)
{
    pthread_mutex_lock(&work_lock);
    if (request->opcode <= EL_RPC_ABC_RESET)
	executions[request->opcode]++;
    if (hold_dispatch) {
	hold_dispatch = false;
	dispatch_entered = true;
	pthread_cond_broadcast(&work_changed);
	while (!dispatch_release)
	    pthread_cond_wait(&work_changed, &work_lock);
    }
    pthread_mutex_unlock(&work_lock);
}
/* RV32_IMPLEMENTATION */

typedef uint32_t TickType_t, EventBits_t;
typedef pthread_mutex_t *SemaphoreHandle_t;
typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t changed;
    uint32_t bits;
} *EventGroupHandle_t;
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_INVALID_ARG 3
#define ESP_ERR_TIMEOUT 4
#define ESP_ERR_INVALID_RESPONSE 5
#define pdTRUE 1
#define pdFALSE 0
#define portMAX_DELAY UINT32_MAX
#define configTICK_RATE_HZ 1000
#define pdMS_TO_TICKS(x) (x)
#define null_check(x) ({ __auto_type _x = (x); assert(_x); _x; })
#define FPGA_CMD_IRQ(x) (x)
#define FPGA_CMD_ACK(x) ((x) << 3)
#define FPGA_CMD_RD 64
struct fpga_iov {
    unsigned int cmd;
    union { const volatile void *addr; uint32_t iaddr; };
    union { const void *wdata; void *rdata; };
    size_t len;
};
static struct esplink_rpc_desc *host_descriptor;
static uint32_t session_writes, spi_calls, max_spi;
static bool fail_commit, tear_response, oversized_response, restart_chunk;
static struct esplink_head host_head;
static _Thread_local bool service_context;
static pthread_mutex_t service_lock = PTHREAD_MUTEX_INITIALIZER;
void esprpc_start(const struct esplink_head *head);
void esprpc_poll(void);

static struct timespec deadline(uint32_t ms)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += ms / 1000;
    ts.tv_nsec += (long)(ms % 1000) * 1000000;
    if (ts.tv_nsec >= 1000000000) {
	ts.tv_sec++;
	ts.tv_nsec -= 1000000000;
    }
    return ts;
}
static SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    SemaphoreHandle_t m = malloc(sizeof *m);
    assert(m && !pthread_mutex_init(m, NULL));
    return m;
}
static int xSemaphoreTake(SemaphoreHandle_t m, TickType_t timeout)
{
    struct timespec until = deadline(timeout);
    return !pthread_mutex_timedlock(m, &until);
}
static void xSemaphoreGive(SemaphoreHandle_t m)
{
    assert(!pthread_mutex_unlock(m));
}
static EventGroupHandle_t xEventGroupCreate(void)
{
    EventGroupHandle_t g = calloc(1, sizeof *g);
    assert(g && !pthread_mutex_init(&g->lock, NULL) &&
	   !pthread_cond_init(&g->changed, NULL));
    return g;
}
static uint32_t xEventGroupSetBits(EventGroupHandle_t g, uint32_t bits)
{
    pthread_mutex_lock(&g->lock);
    g->bits |= bits;
    uint32_t result = g->bits;
    pthread_cond_broadcast(&g->changed);
    pthread_mutex_unlock(&g->lock);
    return result;
}
static void xEventGroupClearBits(EventGroupHandle_t g, uint32_t bits)
{
    pthread_mutex_lock(&g->lock);
    g->bits &= ~bits;
    pthread_mutex_unlock(&g->lock);
}
static uint32_t xEventGroupWaitBits(EventGroupHandle_t g, uint32_t bits,
				  int clear, int all, TickType_t timeout)
{
    struct timespec until = deadline(timeout);
    pthread_mutex_lock(&g->lock);
    int rv = 0;
    while (!rv && (all ? (g->bits & bits) != bits : !(g->bits & bits)))
	rv = pthread_cond_timedwait(&g->changed, &g->lock, &until);
    uint32_t result = g->bits;
    if (clear)
	g->bits &= ~bits;
    pthread_mutex_unlock(&g->lock);
    return result;
}
static TickType_t xTaskGetTickCount(void) { return timer_now(); }
static void *xmalloc_dma(size_t size) { return null_check(malloc(size)); }
static uint32_t esp_random(void)
{
    static uint32_t session = 100;
    return ++session;
}
static bool fpga_service_context(void) { return service_context; }
static void fpga_service_call(void (*function)(void *), void *arg)
{
    assert(!service_context);
    pthread_mutex_lock(&service_lock);
    service_context = true;
    function(arg);
    service_context = false;
    pthread_mutex_unlock(&service_lock);
}
static esp_err_t fpga_iov(const struct fpga_iov *iov, size_t count)
{
    assert(service_context);
    for (size_t i = 0; i < count; i++) {
	uint32_t address = iov[i].iaddr;
	assert(address >= SDRAM_ADDR && address + iov[i].len <=
	       SDRAM_ADDR + (1U << SDRAM_BITS));
	assert(iov[i].len <= 4096);
	spi_calls++;
	if (iov[i].len > max_spi)
	    max_spi = iov[i].len;
	if (iov[i].cmd & FPGA_CMD_RD) {
	    memcpy(iov[i].rdata, (void *)(uintptr_t)address, iov[i].len);
	    if (tear_response && address == host_descriptor->response + 32 &&
		*(uint32_t *)iov[i].rdata) {
		(*(uint32_t *)iov[i].rdata)--;
		tear_response = false;
	    }
	    if (oversized_response && address == host_descriptor->response) {
		((struct esplink_rpc_response *)iov[i].rdata)->length =
		    EL_RPC_MAX_DATA + 1;
	    }
	} else {
	    memcpy((void *)(uintptr_t)address, iov[i].wdata, iov[i].len);
	    if (address == host_descriptor->control) {
		pthread_mutex_lock(&work_lock);
		session_writes++;
		pthread_cond_broadcast(&work_changed);
		pthread_mutex_unlock(&work_lock);
	    }
	    if (restart_chunk && address == host_descriptor->payload) {
		restart_chunk = false;
		esprpc_start(NULL);
	    }
	    if ((iov[i].cmd & 7) == EL_DIRQ_RPC) {
		maintenance_request(MAINTENANCE_RPC);
		if (fail_commit && address == host_descriptor->request + 32) {
		    fail_commit = false;
		    return ESP_FAIL; /* Accepted commit, but its SPI completion is lost */
		}
	    }
	}
    }
    return ESP_OK;
}
static esp_err_t fpga_io_read(unsigned int cmd, const volatile void *address,
			      void *data, size_t size)
{
    struct fpga_iov iov = {
	.cmd = cmd | FPGA_CMD_RD, .iaddr = (uintptr_t)address,
	.rdata = data, .len = size
    };
    return fpga_iov(&iov, 1);
}
static esp_err_t fpga_io_write(unsigned int cmd, const volatile void *address,
			       const void *data, size_t size)
{
    struct fpga_iov iov = {
	.cmd = cmd, .iaddr = (uintptr_t)address, .wdata = data, .len = size
    };
    return fpga_iov(&iov, 1);
}
static uint32_t fpga_io_status(unsigned int cmd)
{
    assert(service_context && cmd == FPGA_CMD_ACK(EL_UIRQ_RPC));
    return 0;
}
/* ESP32_IMPLEMENTATION */

typedef struct {
    int method;
    size_t content_len, consumed, reply_length;
    const uint8_t *body;
    uint8_t *reply;
    unsigned int status;
    bool broken;
} httpd_req_t;
#define HTTP_POST 1
#define HTTP_GET 2
#define HTTP_ERR(req,code,text) ((void)(text), (req)->status = (code), ESP_FAIL)
static void *xmalloc(size_t size) { return null_check(malloc(size)); }
static int httpd_req_recv(httpd_req_t *req, char *buf, size_t size)
{
    if (req->broken)
	return -1;
    size = Min(size, Min(req->content_len - req->consumed, 7));
    memcpy(buf, req->body + req->consumed, size);
    req->consumed += size;
    return size;
}
static void httpd_resp_set_type(httpd_req_t *req __unused, const char *type)
{
    assert(!strcmp(type, "application/octet-stream"));
}
static void httpd_resp_set_hdr(httpd_req_t *req __unused,
			       const char *name, const char *value)
{
    assert(!strcmp(name, "Cache-Control") && !strcmp(value, "no-store"));
}
static esp_err_t httpd_resp_send(httpd_req_t *req, const char *data, size_t size)
{
    req->reply = xmalloc(size);
    memcpy(req->reply, data, size);
    req->reply_length = size;
    req->status = 200;
    return ESP_OK;
}
/* HTTP_IMPLEMENTATION */

static void poll_service(void *arg __unused) { esprpc_poll(); }
static void start_service(void *arg) { esprpc_start(arg); }
static void abandon_service(void *arg __unused)
{
    struct rpc_step step = { .action = RPC_ABANDON };
    step_service(&step);
}
static void *rv_worker(void *arg __unused)
{
    context = 7;
    pthread_mutex_lock(&work_lock);
    while (!worker_stop) {
	while (!work_pending && !worker_stop)
	    pthread_cond_wait(&work_changed, &work_lock);
	if (worker_stop)
	    break;
	work_pending = false;
	pthread_mutex_unlock(&work_lock);
	rpc_process();
	fpga_service_call(poll_service, NULL);
	pthread_mutex_lock(&work_lock);
    }
    pthread_mutex_unlock(&work_lock);
    return NULL;
}
static struct esplink_rpc_response invoke(uint32_t opcode, uint32_t handle,
					 const void *data, uint32_t length,
					 void *out, uint32_t capacity,
					 uint64_t offset)
{
    struct esplink_rpc_request req = {
	.opcode = opcode, .length = length, .max_output = capacity,
	.arg = { handle, offset, offset >> 32,
		 opcode == EL_RPC_READ ? capacity : length }
    };
    struct esplink_rpc_response rsp;
    esp_err_t err = esprpc_call(&req, data, &rsp, out, 2000);
    if (err)
	fprintf(stderr, "RPC opcode %u: transport error %d\n", opcode, err);
    assert(!err);
    return rsp;
}
static uint32_t open_file(const char *path, uint32_t flags)
{
    struct esplink_rpc_response rsp =
	invoke(EL_RPC_OPEN, flags, path, strlen(path) + 1, NULL, 0, 0);
    assert(rsp.status == EL_RPC_OK && rsp.result[0]);
    return rsp.result[0];
}

static void http_cases(void)
{
    uint8_t body[sizeof(struct esplink_rpc_request) + EL_RPC_MAX_DATA];
    struct esplink_rpc_request request = { .opcode = EL_RPC_ABC_RESET };
    memcpy(body, &request, sizeof request);
    httpd_req_t req = {
	.method = HTTP_POST, .content_len = sizeof request, .body = body
    };
    assert(httpd_rpc(&req) == ESP_OK && req.status == 200 &&
	   req.reply_length == sizeof(struct esplink_rpc_response));
    struct esplink_rpc_response response;
    memcpy(&response, req.reply, sizeof response);
    assert(response.status == EL_RPC_OK);
    free(req.reply);
    req = (httpd_req_t){ .method = HTTP_GET };
    assert(httpd_rpc(&req) && req.status == 405);
    req = (httpd_req_t){
	.method = HTTP_POST, .content_len = sizeof request - 1, .body = body
    };
    assert(httpd_rpc(&req) && req.status == 400);
    request.sequence = 1;
    memcpy(body, &request, sizeof request);
    req = (httpd_req_t){
	.method = HTTP_POST, .content_len = sizeof request, .body = body
    };
    assert(httpd_rpc(&req) && req.status == 400);
    request.sequence = 0;
    request.opcode = EL_RPC_OPEN;
    request.arg[0] = EL_RPC_OPEN_READ;
    request.length = 13;
    memcpy(body, &request, sizeof request);
    memcpy(body + sizeof request, "transfer.bin", request.length);
    req = (httpd_req_t){
	.method = HTTP_POST, .content_len = sizeof request + request.length,
	.body = body
    };
    assert(!httpd_rpc(&req) && req.status == 200);
    memcpy(&response, req.reply, sizeof response);
    assert(response.status == EL_RPC_OK);
    uint32_t handle = response.result[0];
    free(req.reply);
    request = (struct esplink_rpc_request) {
	.opcode = EL_RPC_READ, .max_output = 512, .arg = {handle, 13, 0, 512}
    };
    memcpy(body, &request, sizeof request);
    req = (httpd_req_t){
	.method = HTTP_POST, .content_len = sizeof request, .body = body
    };
    assert(!httpd_rpc(&req) && req.status == 200);
    memcpy(&response, req.reply, sizeof response);
    assert(response.status == EL_RPC_OK && response.length == 512 &&
	   req.reply_length == sizeof response + 512);
    free(req.reply);
    assert(invoke(EL_RPC_CLOSE, handle, NULL, 0, NULL, 0, 0).status == EL_RPC_OK);
    req = (httpd_req_t){
	.method = HTTP_POST, .content_len = sizeof request, .body = body,
	.broken = true
    };
    assert(httpd_rpc(&req) && req.status == 400);
    fpga_service_call(start_service, NULL);
    req = (httpd_req_t){
	.method = HTTP_POST, .content_len = sizeof request, .body = body
    };
    assert(httpd_rpc(&req) && req.status == 503);
    fpga_service_call(start_service, &host_head);
}

static void rpc_file_cases(void)
{
    FIL abc;
    assert(f_open(&abc, "abc.img", FA_CREATE_ALWAYS | FA_WRITE) == FR_OK);
    struct esplink_rpc_response rsp = invoke(EL_RPC_OPEN, EL_RPC_OPEN_WRITE |
	EL_RPC_CREATE_ALWAYS, "abc.img", 8, NULL, 0, 0);
    assert(rsp.status == EL_RPC_BUSY && rsp.detail == FR_LOCKED);
    assert(f_close(&abc) == FR_OK);

    uint32_t handle = open_file("transfer.bin", EL_RPC_OPEN_READ |
			       EL_RPC_OPEN_WRITE | EL_RPC_CREATE_ALWAYS);
    BYTE data[EL_RPC_MAX_DATA], copy[EL_RPC_MAX_DATA];
    for (unsigned int i = 0; i < sizeof data; i++)
	data[i] = (i >> 9) ^ i ^ 0xb6;
    rsp = invoke(EL_RPC_READ, handle, NULL, 0, copy, 32, 4096);
    assert(rsp.status == EL_RPC_OK && !rsp.length && rsp.result[1]);
    rsp = invoke(EL_RPC_STAT, 0, "transfer.bin", 13, NULL, 0, 0);
    assert(rsp.status == EL_RPC_OK && !rsp.result[0]);
    rsp = invoke(EL_RPC_WRITE, handle, data, sizeof data, NULL, 0, 13);
    assert(rsp.status == EL_RPC_OK && rsp.result[0] == sizeof data);
    unsigned int writes = executions[EL_RPC_WRITE];
    maintenance_request(MAINTENANCE_RPC);
    maintenance_request(MAINTENANCE_RPC);
    rsp = invoke(EL_RPC_SYNC, handle, NULL, 0, NULL, 0, 0);
    assert(rsp.status == EL_RPC_OK && executions[EL_RPC_WRITE] == writes);
    tear_response = true;
    rsp = invoke(EL_RPC_READ, handle, NULL, 0, copy, sizeof copy, 13);
    assert(rsp.status == EL_RPC_OK && rsp.length == sizeof data &&
	   !memcmp(data, copy, sizeof data) && !tear_response);
    rsp = invoke(EL_RPC_CLOSE, handle, NULL, 0, NULL, 0, 0);
    assert(rsp.status == EL_RPC_OK);
    uint32_t next = open_file("transfer.bin", EL_RPC_OPEN_READ);
    assert(next != handle);
    rsp = invoke(EL_RPC_READ, handle, NULL, 0, copy, 16, 0);
    assert(rsp.status == EL_RPC_BAD_HANDLE);
    rsp = invoke(EL_RPC_WRITE, next, data, 16, NULL, 0, 0);
    assert(rsp.status == EL_RPC_DENIED);
    assert(invoke(EL_RPC_CLOSE, next, NULL, 0, NULL, 0, 0).status == EL_RPC_OK);

    rsp = invoke(EL_RPC_OPEN, EL_RPC_OPEN_READ, "bad\0name", 9, NULL, 0, 0);
    assert(rsp.status == EL_RPC_BAD_REQUEST);
    rsp = invoke(EL_RPC_OPEN, EL_RPC_OPEN_READ, "no-terminator", 13, NULL, 0, 0);
    assert(rsp.status == EL_RPC_BAD_REQUEST);
    rsp = invoke(999, 0, NULL, 0, NULL, 0, 0);
    assert(rsp.status == EL_RPC_UNSUPPORTED);
    uint32_t files[EL_RPC_HANDLES];
    for (unsigned int i = 0; i < EL_RPC_HANDLES; i++)
	files[i] = open_file("transfer.bin", EL_RPC_OPEN_READ);
    rsp = invoke(EL_RPC_OPEN, EL_RPC_OPEN_READ, "transfer.bin", 13, NULL, 0, 0);
    assert(rsp.status == EL_RPC_NO_HANDLES);
    for (unsigned int i = 0; i < EL_RPC_HANDLES; i++)
	assert(invoke(EL_RPC_CLOSE, files[i], NULL, 0, NULL, 0, 0).status == EL_RPC_OK);

    rsp = invoke(EL_RPC_OPENDIR, 0, "", 1, NULL, 0, 0);
    assert(rsp.status == EL_RPC_OK);
    uint32_t dir = rsp.result[0];
    rsp = invoke(EL_RPC_READDIR, dir, NULL, 0, copy, 4, 0);
    assert(rsp.status == EL_RPC_TOO_SMALL && rsp.result[2] > 4);
    unsigned int entries = 0;
    do {
	rsp = invoke(EL_RPC_READDIR, dir, NULL, 0, copy, 40, 0);
	assert(rsp.status == EL_RPC_OK);
	for (unsigned int offset = 0; offset < rsp.length;) {
	    struct esplink_rpc_dirent *entry = (void *)(copy + offset);
	    assert(entry->length % 4 == 0 && entry->name_length &&
		   entry->length >= sizeof *entry + entry->name_length);
	    offset += entry->length;
	    assert(offset <= rsp.length);
	    entries++;
	}
    } while (!rsp.result[1]);
    assert(entries == 2);
    assert(invoke(EL_RPC_CLOSEDIR, dir, NULL, 0, NULL, 0, 0).status == EL_RPC_OK);
    assert(invoke(EL_RPC_CLOSEDIR, dir, NULL, 0, NULL, 0, 0).status == EL_RPC_BAD_HANDLE);

    ABC_BUSCTL = 0x15;
    uint64_t before = timer_now();
    rsp = invoke(EL_RPC_ABC_RESET, 0, NULL, 0, NULL, 0, 0);
    assert(rsp.status == EL_RPC_OK && timer_now() - before >= 20 &&
	   ABC_BUSCTL == 0x15);
}

static struct esplink_rpc_response resumed;
static void *resume_call(void *arg __unused)
{
    context = 5;
    resumed = invoke(EL_RPC_OPEN, EL_RPC_OPEN_READ, "abandoned.bin", 14,
		     NULL, 0, 0);
    return NULL;
}
static void rpc_abandon_cases(void)
{
    uint32_t handle = open_file("abandoned.bin", EL_RPC_OPEN_READ |
			       EL_RPC_OPEN_WRITE | EL_RPC_CREATE_ALWAYS);
    BYTE data[EL_RPC_MAX_DATA], copy[EL_RPC_MAX_DATA];
    memset(data, 0x73, sizeof data);
    pthread_mutex_lock(&work_lock);
    hold_dispatch = true;
    dispatch_entered = dispatch_release = false;
    pthread_mutex_unlock(&work_lock);
    struct esplink_rpc_request req = {
	.opcode = EL_RPC_WRITE, .length = sizeof data,
	.arg = {handle, 0, 0, sizeof data}
    };
    struct esplink_rpc_response rsp;
    assert(esprpc_call(&req, data, &rsp, NULL, 30) == ESP_ERR_TIMEOUT);
    pthread_mutex_lock(&work_lock);
    assert(dispatch_entered);
    unsigned int writes = session_writes;
    pthread_t caller;
    assert(!pthread_create(&caller, NULL, resume_call, NULL));
    while (session_writes == writes)
	pthread_cond_wait(&work_changed, &work_lock);
    assert(!memcmp(rpc_payload, data, sizeof data));
    memset(data, 0, sizeof data); /* The old caller's buffer is no longer owned */
    dispatch_release = true;
    pthread_cond_broadcast(&work_changed);
    pthread_mutex_unlock(&work_lock);
    pthread_join(caller, NULL);
    assert(resumed.status == EL_RPC_OK);
    rsp = invoke(EL_RPC_READ, handle, NULL, 0, copy, sizeof copy, 0);
    assert(rsp.status == EL_RPC_BAD_HANDLE);
    rsp = invoke(EL_RPC_READ, resumed.result[0], NULL, 0, copy, sizeof copy, 0);
    assert(rsp.status == EL_RPC_OK && rsp.length == sizeof copy);
    for (unsigned int i = 0; i < sizeof copy; i++)
	assert(copy[i] == 0x73);
    assert(invoke(EL_RPC_CLOSE, resumed.result[0], NULL, 0, NULL, 0, 0).status ==
	   EL_RPC_OK);

    handle = open_file("abandoned.bin", EL_RPC_OPEN_WRITE);
    assert(invoke(EL_RPC_WRITE, handle, data, 16, NULL, 0, 0).status == EL_RPC_OK);
    fail_write = true;
    assert(invoke(EL_RPC_CLOSE, handle, NULL, 0, NULL, 0, 0).status == EL_RPC_IO);
    assert(invoke(EL_RPC_SYNC, handle, NULL, 0, NULL, 0, 0).status == EL_RPC_IO);
    uint32_t old_session = host_descriptor->session;
    fpga_service_call(abandon_service, NULL);
    req = (struct esplink_rpc_request) { .opcode = EL_RPC_STAT, .length = 13 };
    assert(esprpc_call(&req, "transfer.bin", &rsp, NULL, 50) == ESP_ERR_TIMEOUT);
    assert(host_descriptor->session == old_session);
    fail_write = false;
    assert(invoke(EL_RPC_STAT, 0, "transfer.bin", 13, NULL, 0, 0).status ==
	   EL_RPC_OK);
    assert(invoke(EL_RPC_CLOSE, handle, NULL, 0, NULL, 0, 0).status ==
	   EL_RPC_BAD_HANDLE);

    handle = open_file("lost-open.bin", EL_RPC_OPEN_READ |
		      EL_RPC_OPEN_WRITE | EL_RPC_CREATE_ALWAYS);
    req = (struct esplink_rpc_request) {
	.opcode = EL_RPC_WRITE, .length = 16, .arg = {handle, 0, 0, 16}
    };
    fail_commit = true;
    unsigned int executions_before = executions[EL_RPC_WRITE];
    assert(esprpc_call(&req, data, &rsp, NULL, 1000) == ESP_FAIL);
    handle = open_file("lost-open.bin", EL_RPC_OPEN_READ);
    assert(executions[EL_RPC_WRITE] <= executions_before + 1);
    assert(invoke(EL_RPC_CLOSE, handle, NULL, 0, NULL, 0, 0).status == EL_RPC_OK);
}

static void rpc_restart_cases(void)
{
    struct esplink_rpc_request req = { .opcode = EL_RPC_STAT, .length = 13 };
    struct esplink_rpc_response rsp;
    const char *path = "transfer.bin";
    restart_chunk = true;
    assert(esprpc_call(&req, path, &rsp, NULL, 1000) == ESP_ERR_INVALID_STATE);
    fpga_service_call(start_service, &host_head);
    assert(invoke(EL_RPC_STAT, 0, path, 13, NULL, 0, 0).status == EL_RPC_OK);
    oversized_response = true;
    assert(esprpc_call(&req, path, &rsp, NULL, 1000) == ESP_ERR_INVALID_RESPONSE);
    oversized_response = false;
    assert(invoke(EL_RPC_STAT, 0, path, 13, NULL, 0, 0).status == EL_RPC_OK);
    struct esplink_head old = host_head;
    old.hlen = offsetof(struct esplink_head, rpc);
    fpga_service_call(start_service, &old);
    unsigned int before = spi_calls;
    assert(esprpc_call(&req, path, &rsp, NULL, 1000) == ESP_ERR_INVALID_STATE);
    assert(spi_calls == before);
    fpga_service_call(start_service, &host_head);
    assert(invoke(EL_RPC_STAT, 0, path, 13, NULL, 0, 0).status == EL_RPC_OK);
    uint32_t saved = host_descriptor->payload;
    host_descriptor->payload = host_descriptor->request;
    fpga_service_call(start_service, &host_head);
    assert(esprpc_call(&req, path, &rsp, NULL, 1000) == ESP_ERR_INVALID_STATE);
    host_descriptor->payload = saved;
    fpga_service_call(start_service, &host_head);
    assert(invoke(EL_RPC_STAT, 0, path, 13, NULL, 0, 0).status == EL_RPC_OK);
    client.sequence = last_sequence = UINT32_MAX;
    rsp = invoke(EL_RPC_STAT, 0, path, 13, NULL, 0, 0);
    assert(rsp.status == EL_RPC_OK && rsp.sequence == 1);
}

static void reject_service_call(void *arg __unused)
{
    struct esplink_rpc_request req = { .opcode = EL_RPC_ABC_RESET };
    struct esplink_rpc_response rsp;
    assert(esprpc_call(&req, NULL, &rsp, NULL, 1000) == ESP_ERR_INVALID_STATE);
}

int main(void)
{
    filesystem_main();
    static FATFS fs;
    format_media();
    assert(fatfs_mount(&fs, "", 1) == FR_OK);
    host_descriptor = (void *)(uintptr_t)rpc_init();
    rpc_start();
    esprpc_init();
    host_head = (struct esplink_head) {
	.hlen = sizeof host_head, .rpc = (uintptr_t)host_descriptor
    };
    fpga_service_call(start_service, &host_head);
    pthread_t worker, timer;
    timer_stop = false;
    assert(!pthread_create(&timer, NULL, timer_worker, NULL));
    assert(!pthread_create(&worker, NULL, rv_worker, NULL));
    rpc_file_cases();
    http_cases();
    rpc_abandon_cases();
    rpc_restart_cases();
    fpga_service_call(reject_service_call, NULL);
    rpc_shutdown();
    assert(invoke(EL_RPC_STAT, 0, "transfer.bin", 13, NULL, 0, 0).status ==
	   EL_RPC_STOPPED);
    pthread_mutex_lock(&work_lock);
    worker_stop = true;
    pthread_cond_broadcast(&work_changed);
    pthread_mutex_unlock(&work_lock);
    pthread_join(worker, NULL);
    disable_irqs();
    timer_stop = true;
    pthread_cond_broadcast(&changed);
    set_irqs(1);
    pthread_join(timer, NULL);
    assert(max_spi == 4096 && executions[EL_RPC_ABC_RESET] == 2);
    puts("PASS: RPC chunking, file/directory operations, reset, duplicate "
	 "suppression, abandonment/draining, restart, bounds and shutdown");
}
