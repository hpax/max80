/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "common.h"
#include "io.h"
#include "abcio.h"
#include "boardinfo_fpga.h"
#include "services.h"
#include "thread.h"
#include <notifier.h>

#define FILESYSTEM_EVENTS \
    (FILESYSTEM_POLL | FILESYSTEM_CONFIG | FILESYSTEM_SHUTDOWN)
#define MAINTENANCE_EVENTS (MAINTENANCE_RTC | MAINTENANCE_BOARDINFO)

static __sbss notifier_t filesystem_events, filesystem_done, maintenance_events;
static bool filesystem_started;
static bool filesystem_stopped;

__hot __preserve_most void filesystem_request(uint32_t events)
{
    notifier_send(&filesystem_events, events);
}

__hot __preserve_most void maintenance_request(uint32_t events)
{
    notifier_send(&maintenance_events, events);
}

static __preserve_none void filesystem_service(void *arg __unused)
{
    for (;;) {
	uint32_t events = notifier_wait(&filesystem_events, FILESYSTEM_EVENTS,
					FILESYSTEM_EVENTS);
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
	uint32_t events = notifier_wait(&maintenance_events, MAINTENANCE_EVENTS,
					MAINTENANCE_EVENTS);
	if (events & MAINTENANCE_RTC)
	    write_rtc();
	if (events & MAINTENANCE_BOARDINFO)
	    rom_update_boardinfo();
    }
}

void filesystem_shutdown(void)
{
    if (!filesystem_started) {
	abcdisk_shutdown();
	return;
    }
    if (this_context() == FILESYSTEM_THREAD) {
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
    filesystem_started = true;
    filesystem_request(FILESYSTEM_POLL);
    launch_thread(FILESYSTEM_THREAD, filesystem_service, NULL);
    launch_thread(MAINTENANCE_THREAD, maintenance_service, NULL);
}
