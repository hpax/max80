#include "common.h"
#include "io.h"
#include "abcio.h"
#include "boardinfo_fpga.h"
#include "services.h"
#include "thread.h"
#include "rpc.h"
#include <notifier.h>

#define FILESYSTEM_EVENTS \
    (FILESYSTEM_POLL | FILESYSTEM_CONFIG | FILESYSTEM_SHUTDOWN)
#define MAINTENANCE_EVENTS \
    (MAINTENANCE_RTC | MAINTENANCE_BOARDINFO | MAINTENANCE_RPC)

__bss_hot notifier_t filesystem_events, maintenance_events;
static notifier_t filesystem_done;
static bool filesystem_started;
static bool filesystem_stopped;

static __preserve_none void filesystem_service(void *arg __unused)
{
    for (;;) {
	uint32_t events = notifier_wait(&filesystem_events, -1, -1);
	if (events & FILESYSTEM_SHUTDOWN) {
	    filesystem_shutdown();
	    continue;
	}
	if (filesystem_stopped)
	    continue;
	if (events & FILESYSTEM_CONFIG)
	    abcdisk_config();
	abcdisk_io_poll();
    }
}

static __preserve_none void maintenance_service(void *arg __unused)
{
    for (;;) {
	uint32_t events = notifier_wait(&maintenance_events, -1, -1);
	if (events & MAINTENANCE_RPC)
	    rpc_process();
	if (events & MAINTENANCE_RTC)
	    write_rtc();
	if (events & MAINTENANCE_BOARDINFO)
	    rom_update_boardinfo();
    }
}

void filesystem_shutdown(void)
{
    if (!filesystem_started) {
	rpc_shutdown();
	abcdisk_shutdown();
	return;
    }
    if (this_context() == FILESYSTEM_THREAD) {
	if (!filesystem_stopped)
	    rpc_shutdown();
	if (!filesystem_stopped)
	    abcdisk_shutdown();
	filesystem_stopped = true;
	notifier_send(&filesystem_done, 1);
	return;
    }
    filesystem_request(FILESYSTEM_SHUTDOWN);
    notifier_wait(&filesystem_done, 0, 1);
}

void services_init(void)
{
    rpc_start();
    filesystem_started = true;
    filesystem_request(FILESYSTEM_POLL);
    launch_thread(FILESYSTEM_THREAD, filesystem_service, NULL);
    launch_thread(MAINTENANCE_THREAD, maintenance_service, NULL);
}
