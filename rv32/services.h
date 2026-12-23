/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#ifndef SERVICES_H
#define SERVICES_H

#include "common.h"
#include <notifier.h>

enum abc_events {
    ABCEVENT_ESP	=  1,
    ABCEVENT_NET	=  2,
    ABCEVENT_BUSIO	=  4,
    ABCEVENT_TICK	=  8,	/* ~32 Hz poll tick */
    ABCEVENT_DEVCHANGE	= 16
};
extern notifier_t abc_notifier;
static inline void abc_request(enum abc_events what)
{
    notifier_send(&abc_notifier, what);
}

enum filesystem_event {
    FILESYSTEM_POLL	= 1,
    FILESYSTEM_CONFIG	= 2,
    FILESYSTEM_SHUTDOWN	= 4
};
extern notifier_t filesystem_events;
static inline void filesystem_request(enum filesystem_event events)
{
    notifier_send(&filesystem_events, events);
}
void filesystem_shutdown(void);

enum maintenance_event {
    MAINTENANCE_RTC = 1,
    MAINTENANCE_BOARDINFO = 2
};
extern notifier_t maintenance_events;
static inline void maintenance_request(enum maintenance_event events)
{
    notifier_send(&maintenance_events, events);
}
void services_init(void);

#endif /* SERVICES_H */
