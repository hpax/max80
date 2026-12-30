#pragma once

#include "common.h"
#include "esprpc.h"

extern_c void esprpc_init(void);
/* FPGA-service context only: discover/stop/poll the optional mailbox. */
struct esplink_head;
extern_c void esprpc_start(const struct esplink_head *head);
extern_c void esprpc_stop(void);
extern_c void esprpc_poll(void);

/*
 * Task-context synchronous call; never call from the FPGA service task.
 * Input/output may alias. length/max_output bound the buffers to <=16 KiB.
 * session/sequence are supplied by the client, not by the caller.
 * ESP_OK means a valid response, whose RPC status/detail must still be checked.
 * A transport error or timeout invalidates the session and all its handles;
 * subsequent calls drain the old operation by negotiating a new session.
 * No modifying request is automatically retried.
 * Timeouts are checked between synchronous SPI chunks and in peer waits;
 * they do not cancel an in-progress FPGA-service callback.
 */
extern_c esp_err_t esprpc_call(const struct esplink_rpc_request *request,
			      const void *input,
			      struct esplink_rpc_response *response,
			      void *output, uint32_t timeout_ms);
