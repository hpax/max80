/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "sysvars.h"

#define __dram_bss
#define CONFIG_BUFSIZE 16384
#define ABC_BUSCTL_RESET 1
#define SYS_RESET_SOFT 1
static uint32_t ABC_BUSCTL = 0x20;
static unsigned int resets, delays;
static void con_puts(const char *text) { (void)text; }
static void udelay(unsigned int us) { assert(us == 20000); delays++; }
static void shutdown(unsigned int kind) { assert(kind == SYS_RESET_SOFT); resets++; }
static size_t string_size(sysvar_type_t type, sysvar_t value)
{
    (void)type;
    return strlen(value.v_str) + 1;
}
static const struct sysvar_ops string_ops = {
    .datasize = SYSVAR_DATASIZE_VARIABLE, .get_datasize = string_size
};
const sysvar_type_t sysvar_types[sysvar_count] = {
    [config_abc_netserv_host] = &string_ops,
    [status_hostname] = &string_ops
};
const sysvar_ns_t sysvar_ns[sysvar_nscount+1] = {
    [sysvar_ns_config] = { "config", config_LANG },
    [sysvar_ns_status] = { "status", status_heap_spiram_free }
};
sysvar_t sysvar_val[sysvar_count];
bool sysvar_isset[sysvar_count];
/* IMPLEMENTATION */

static void incoming(const char *host, unsigned int heap, bool reset,
                      size_t padding)
{
    sysvar_t values[sysvar_count] = {0};
    char *data = config_buf + sizeof values + padding;
    if (host) {
        strcpy(data, host);
        values[config_abc_netserv_host].v_str = data;
        data += strlen(data) + 1;
    }
    values[config_abc_netserv_port].v_uint = 4680;
    values[config_abc_reset].v_bool = reset;
    values[config_fpga_reset].v_bool = reset;
    values[status_heap_spiram_free].v_uint = heap;
    strcpy(data, "esp");
    values[status_hostname].v_str = data;
    memcpy(config_buf, values, sizeof values);
    do_update_config = true;
}

int main(void)
{
    incoming("first", 100, false, 0);
    assert(update_config() && _configured && !do_update_config);
    assert(!strcmp(getvar_str(config_abc_netserv_host), "first"));
    incoming("first", 100, false, 0);
    assert(!update_config());
    incoming("first", 200, false, 8);
    assert(!update_config() && !do_update_config);
    assert(getvar_uint(status_heap_spiram_free) == 200);
    assert(!strcmp(getvar_str(status_hostname), "esp"));
    incoming("other", 200, false, 8);
    assert(!strcmp(getvar_str(config_abc_netserv_host), "first"));
    assert(update_config());
    assert(!strcmp(getvar_str(config_abc_netserv_host), "other"));
    incoming(NULL, 200, false, 0);
    assert(update_config() && !getvar_str(config_abc_netserv_host));
    incoming(NULL, 200, false, 0);
    assert(!update_config());
    incoming("", 200, false, 0);
    assert(update_config() && !strcmp(getvar_str(config_abc_netserv_host), ""));
    incoming("other", 200, true, 0);
    assert(update_config() && delays == 1 && resets == 1 && ABC_BUSCTL == 0x20);
    incoming("other", 300, true, 8);
    assert(!update_config() && delays == 1 && resets == 1);
    puts("PASS: unchanged configuration/status-only updates do not reset devices; string edits and resets still apply");
    return 0;
}
