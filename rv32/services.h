/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#ifndef SERVICES_H
#define SERVICES_H

#include "common.h"

enum filesystem_event {
    FILESYSTEM_POLL = 1,
    FILESYSTEM_CONFIG = 2,
    FILESYSTEM_SHUTDOWN = 4
};

enum maintenance_event {
    MAINTENANCE_RTC = 1,
    MAINTENANCE_BOARDINFO = 2
};

void services_init(void);
__preserve_most void filesystem_request(uint32_t events);
void filesystem_shutdown(void);
__preserve_most void maintenance_request(uint32_t events);

#endif /* SERVICES_H */
