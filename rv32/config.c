/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "common.h"
#include "config.h"
#include "console.h"
#include "io.h"
#include <string.h>

char __dram_bss config_buf[CONFIG_BUFSIZE];
volatile bool do_update_config;
bool _configured;

static union {
    sysvar_t values[sysvar_count];
    char data[CONFIG_BUFSIZE];
} saved_config;

static bool config_changed(void)
{
    for (enum sysvar_enum i = sysvar_ns[sysvar_ns_config].first;
	 i < sysvar_ns[sysvar_ns_status].first; i++) {
	sysvar_t incoming;
	memcpy(&incoming, config_buf + i * sizeof incoming, sizeof incoming);
	sysvar_t current = sysvar_val[i];
	sysvar_type_t type = sysvar_types[i];
	if (sysvar_isptr(type) && current.v_ptr && incoming.v_ptr) {
	    size_t size = sysvar_datasize(type, current);
	    if (size != sysvar_datasize(type, incoming) ||
		memcmp(current.v_ptr, incoming.v_ptr, size))
		return true;
	} else if (memcmp(&current, &incoming, sizeof current)) {
	    return true;
	}
    }
    return false;
}

bool update_config(void)
{
    do_update_config = false;
    bool changed = !_configured || config_changed();

    /* Live strings must survive the next SPI write into config_buf. */
    memcpy(saved_config.data, config_buf, sizeof saved_config);
    memcpy(sysvar_val, saved_config.values, sizeof sysvar_val);
    for (enum sysvar_enum i = sysvar_null; i < sysvar_count; i++) {
	sysvar_type_t type = sysvar_types[i];
	if (sysvar_isptr(type) && sysvar_val[i].v_ptr)
	    sysvar_val[i].v_ptr = saved_config.data +
		((char *)sysvar_val[i].v_ptr - config_buf);
    }
    memset(sysvar_isset, 1, sizeof sysvar_isset);

    con_puts("esp: Configuration received: ");
    if (!changed) {
	con_puts("unchanged\n");
	return false;
    }
    con_puts(_configured ? "update\n" : "initial\n");

#if 0
    con_printf("config_buf = %p\n", config_buf);
    for (enum sysvar_enum i = sysvar_null+1; i < sysvar_count; i++) {
	con_puts(sysvar_name[i]);
	con_putc('=');
	con_puts(notempty(getvar_tostr(i)));
	if (sysvar_isptr(sysvar_types[i]))
	    con_printf(" (%p)", sysvar_val[i].v_ptr);
	con_putc('\n');
    }
#endif

    if (!_configured) {
	_configured = true;
	return true;
    }

    uint32_t busctl = ABC_BUSCTL;

    if (getvar_bool(config_abc_reset)) {
	ABC_BUSCTL = busctl | ABC_BUSCTL_RESET;
	udelay(20000);
    }
    if (getvar_bool(config_fpga_reset)) {
	shutdown(SYS_RESET_SOFT);
    }
    ABC_BUSCTL = busctl;
    return true;
}
