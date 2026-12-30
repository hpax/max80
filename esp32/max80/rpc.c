#include "common.h"
#include "fpga.h"
#include "rpc.h"
#include <esp_random.h>

#define RPC_CHUNK 4096
#define RPC_WAKE 1
#define RPC_SDRAM_END (SDRAM_ADDR + (UINT32_C(1) << SDRAM_BITS))

/* The FPGA service owns all state except the serialized caller's DMA buffer. */
static struct {
    struct esplink_rpc_desc desc;
    uint32_t address, generation, session, requested, sequence;
    bool ready;
    uint8_t *buffer;
    SemaphoreHandle_t lock;
    EventGroupHandle_t wake;
} client;

static bool remote_range(uint32_t address, uint32_t length)
{
    return address >= SDRAM_ADDR && address < RPC_SDRAM_END &&
	length <= RPC_SDRAM_END - address;
}

static bool separate_regions(const struct esplink_rpc_desc *d)
{
    const uint32_t address[] = {
	client.address, d->control, d->request, d->response, d->payload
    };
    const uint32_t length[] = {
	sizeof *d, sizeof(struct esplink_rpc_control),
	sizeof(struct esplink_rpc_request), sizeof(struct esplink_rpc_response),
	d->max_data
    };
    for (unsigned int i = 0; i < ARRAY_SIZE(address); i++)
	for (unsigned int j = i + 1; j < ARRAY_SIZE(address); j++)
	    if (address[i] < address[j] + length[j] &&
		address[j] < address[i] + length[i])
		return false;
    return true;
}

void esprpc_init(void)
{
    client.lock = null_check(xSemaphoreCreateMutex());
    client.wake = null_check(xEventGroupCreate());
    client.buffer = xmalloc_dma(RPC_CHUNK);
}

void esprpc_stop(void)
{
    client.ready = false;
    client.session = client.requested = 0;
    xEventGroupSetBits(client.wake, RPC_WAKE);
}

void esprpc_start(const struct esplink_head *head)
{
    esprpc_stop();
    if (!++client.generation)
	client.generation++;
    if (!head || head->hlen < offsetof(struct esplink_head, rpc) +
	sizeof head->rpc || !head->rpc || (head->rpc & 3) ||
	!remote_range(head->rpc, sizeof client.desc))
	return;
    client.address = head->rpc;
    if (fpga_io_read(0, (void *)(uintptr_t)head->rpc, &client.desc,
		     sizeof client.desc))
	return;
    const struct esplink_rpc_desc *d = &client.desc;
    if (d->version != EL_RPC_VERSION || d->max_data != EL_RPC_MAX_DATA ||
	((d->control | d->request | d->response | d->payload) & 3) ||
	!remote_range(d->control, sizeof(struct esplink_rpc_control)) ||
	!remote_range(d->request, sizeof(struct esplink_rpc_request)) ||
	!remote_range(d->response, sizeof(struct esplink_rpc_response)) ||
	!remote_range(d->payload, d->max_data) || !separate_regions(d))
	return;
    client.ready = true;
}

static esp_err_t read_response(struct esplink_rpc_response *rsp)
{
    uint32_t sequence;
    struct fpga_iov iov[2] = {
	{ .cmd = FPGA_CMD_RD | FPGA_CMD_ACK(EL_UIRQ_RPC),
	  .iaddr = client.desc.response +
	      offsetof(struct esplink_rpc_response, sequence),
	  .rdata = &sequence, .len = sizeof sequence },
	{ .cmd = FPGA_CMD_RD, .iaddr = client.desc.response,
	  .rdata = rsp, .len = sizeof *rsp }
    };
    esp_err_t err = fpga_iov(iov, ARRAY_SIZE(iov));
    if (!err && sequence != rsp->sequence)
	rsp->sequence = 0;
    return err;
}

void esprpc_poll(void)
{
    fpga_io_status(FPGA_CMD_ACK(EL_UIRQ_RPC));
    xEventGroupSetBits(client.wake, RPC_WAKE);
}

enum rpc_action {
    RPC_BEGIN, RPC_SESSION, RPC_UPLOAD, RPC_COMMIT,
    RPC_RESPONSE, RPC_DOWNLOAD, RPC_FINISH, RPC_ABANDON
};
struct rpc_step {
    enum rpc_action action;
    uint32_t generation, session, sequence, offset, length;
    struct esplink_rpc_request request;
    struct esplink_rpc_response response;
    esp_err_t error;
    bool done;
};

static esp_err_t remote_session(uint32_t *session)
{
    return fpga_io_read(0, (void *)(uintptr_t)(client.address +
		       offsetof(struct esplink_rpc_desc, session)),
		       session, sizeof *session);
}

static void step_service(void *arg)
{
    struct rpc_step *step = arg;
    step->done = false;
    step->error = ESP_OK;
    if (step->action == RPC_ABANDON) {
	client.session = client.requested = 0;
	return;
    }
    if (!client.ready || (step->generation &&
	step->generation != client.generation)) {
	step->error = ESP_ERR_INVALID_STATE;
	return;
    }
    step->generation = client.generation;
    uint32_t session;
    step->error = remote_session(&session);
    if (step->error)
	return;
    if (step->action == RPC_BEGIN) {
	if (client.session && session == client.session) {
	    step->session = session;
	    step->done = true;
	    return;
	}
	uint32_t previous;
	step->error = fpga_io_read(0, (void *)(uintptr_t)client.desc.control,
				   &previous, sizeof previous);
	if (step->error)
	    return;
	do {
	    client.requested = esp_random();
	} while (!client.requested || client.requested == session ||
		 client.requested == previous);
	client.session = client.sequence = 0;
	step->session = client.requested;
	step->error = fpga_io_write(FPGA_CMD_IRQ(EL_DIRQ_RPC),
				    (void *)(uintptr_t)client.desc.control,
				    &client.requested, sizeof client.requested);
	return;
    }
    if (step->action == RPC_SESSION) {
	if (session == step->session && client.requested == step->session) {
	    client.session = session;
	    step->done = true;
	} else {
	    /* Re-ring for an old handle whose close/writeback needed a retry. */
	    step->error = fpga_io_write(FPGA_CMD_IRQ(EL_DIRQ_RPC),
					(void *)(uintptr_t)client.desc.control,
					&step->session, sizeof step->session);
	}
	return;
    }
    if (session != step->session || client.session != step->session) {
	step->error = ESP_ERR_INVALID_STATE;
	return;
    }
    switch (step->action) {
    case RPC_UPLOAD:
    case RPC_DOWNLOAD:
	if (step->action == RPC_DOWNLOAD) {
	    step->error = read_response(&step->response);
	    if (step->error)
		break;
	    if (step->response.session != step->session ||
		step->response.sequence != step->sequence) {
		step->error = ESP_ERR_INVALID_STATE;
		break;
	    }
	}
	step->error = step->action == RPC_UPLOAD ?
	    fpga_io_write(0, (void *)(uintptr_t)(client.desc.payload + step->offset),
			  client.buffer, step->length) :
	    fpga_io_read(0, (void *)(uintptr_t)(client.desc.payload + step->offset),
			 client.buffer, step->length);
	break;
    case RPC_COMMIT:
	step->sequence = client.sequence == UINT32_MAX ? 1 : client.sequence + 1;
	step->request.session = step->session;
	step->request.sequence = step->sequence;
	step->error = fpga_io_write(0, (void *)(uintptr_t)client.desc.request,
				    &step->request,
				    offsetof(struct esplink_rpc_request, sequence));
	if (!step->error) {
	    client.sequence = step->sequence;
	    step->error = fpga_io_write(FPGA_CMD_IRQ(EL_DIRQ_RPC),
		(void *)(uintptr_t)(client.desc.request +
		    offsetof(struct esplink_rpc_request, sequence)),
		&step->sequence, sizeof step->sequence);
	}
	break;
    case RPC_RESPONSE:
    case RPC_FINISH:
	step->error = read_response(&step->response);
	if (!step->error)
	    step->done = step->response.session == step->session &&
		step->response.sequence == step->sequence;
	break;
    default:
	step->error = ESP_ERR_INVALID_ARG;
	break;
    }
}

static esp_err_t step_call(struct rpc_step *step, enum rpc_action action)
{
    step->action = action;
    fpga_service_call(step_service, step);
    return step->error;
}

static TickType_t remaining(TickType_t start, TickType_t limit)
{
    TickType_t elapsed = xTaskGetTickCount() - start;
    return elapsed < limit ? limit - elapsed : 0;
}

static esp_err_t wait_step(struct rpc_step *step, enum rpc_action action,
			   TickType_t start, TickType_t limit)
{
    for (;;) {
	TickType_t left = remaining(start, limit);
	if (!left)
	    return ESP_ERR_TIMEOUT;
	xEventGroupClearBits(client.wake, RPC_WAKE);
	esp_err_t err = step_call(step, action);
	if (err || step->done)
	    return err;
	xEventGroupWaitBits(client.wake, RPC_WAKE, pdTRUE, pdFALSE,
			    Min(left, Max(pdMS_TO_TICKS(10), 1)));
    }
}

esp_err_t esprpc_call(const struct esplink_rpc_request *request,
		      const void *input, struct esplink_rpc_response *response,
		      void *output, uint32_t timeout_ms)
{
    if (!request || !response || request->length > EL_RPC_MAX_DATA ||
	request->max_output > EL_RPC_MAX_DATA ||
	(request->length && !input) || (request->max_output && !output) ||
	!timeout_ms)
	return ESP_ERR_INVALID_ARG;
    memset(response, 0, sizeof *response);
    if (!client.lock || fpga_service_context())
	return ESP_ERR_INVALID_STATE;
    uint64_t ticks = (uint64_t)timeout_ms * configTICK_RATE_HZ / 1000;
    TickType_t limit = Min(Max(ticks, 1), (uint64_t)portMAX_DELAY - 1);
    TickType_t start = xTaskGetTickCount();
    if (!xSemaphoreTake(client.lock, limit))
	return ESP_ERR_TIMEOUT;
    struct rpc_step step = { .request = *request };
    esp_err_t err = step_call(&step, RPC_BEGIN);
    if (!err && !step.done)
	err = wait_step(&step, RPC_SESSION, start, limit);
    for (uint32_t offset = 0; !err && offset < request->length;) {
	if (!remaining(start, limit)) {
	    err = ESP_ERR_TIMEOUT;
	    break;
	}
	step.offset = offset;
	step.length = Min(request->length - offset, RPC_CHUNK);
	memcpy(client.buffer, (const uint8_t *)input + offset, step.length);
	err = step_call(&step, RPC_UPLOAD);
	offset += step.length;
    }
    if (!err && !remaining(start, limit))
	err = ESP_ERR_TIMEOUT;
    if (!err)
	err = step_call(&step, RPC_COMMIT);
    if (!err)
	err = wait_step(&step, RPC_RESPONSE, start, limit);
    struct esplink_rpc_response reply = step.response;
    if (!err && reply.length > request->max_output)
	err = ESP_ERR_INVALID_RESPONSE;
    for (uint32_t offset = 0; !err && offset < reply.length;) {
	if (!remaining(start, limit)) {
	    err = ESP_ERR_TIMEOUT;
	    break;
	}
	step.offset = offset;
	step.length = Min(reply.length - offset, RPC_CHUNK);
	err = step_call(&step, RPC_DOWNLOAD);
	if (!err)
	    memcpy((uint8_t *)output + offset, client.buffer, step.length);
	offset += step.length;
    }
    if (!err) {
	err = step_call(&step, RPC_FINISH);
	if (!err && !step.done)
	    err = ESP_ERR_INVALID_RESPONSE;
    }
    if (err)
	step_call(&step, RPC_ABANDON);
    else
	*response = reply;
    xSemaphoreGive(client.lock);
    return err;
}
