/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "sysvars.h"

#define __dram_bss
#define CONFIG_BUFSIZE 16384
typedef union configbuf {
    struct sysvar_header c;
    char data[CONFIG_BUFSIZE];
} configbuf_t;
const uint32_t SYSVAR_HASH[8] = {0x12345678};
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
static const struct sysvar_ops mac_ops = { .datasize = 6 };
const sysvar_type_t sysvar_types[sysvar_count] = {
    [config_abc_netserv_host] = &string_ops,
    [status_hostname] = &string_ops,
    [status_net_ap_mac] = &mac_ops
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
    sysvar_t saved[sysvar_count];
    memcpy(saved, sysvar_val, sizeof saved);
    values[config_abc_netserv_host].v_str = host;
    values[config_abc_netserv_port].v_uint = 4680;
    values[config_abc_reset].v_bool = reset;
    values[config_fpga_reset].v_bool = reset;
    values[status_heap_spiram_free].v_uint = heap;
    values[status_hostname].v_str = "esp";
    memcpy(sysvar_val, values, sizeof values);
    size_t size = sizeof config_buf;
    assert(sysvar_marshall(sysvar_null, sysvar_count, &config_buf, &size) ==
           sysvar_count);
    memcpy(sysvar_val, saved, sizeof saved);
    if (padding) {
        size_t leader = sizeof(config_buf.c) + sizeof values;
        memmove(config_buf.data + leader + padding, config_buf.data + leader,
                size - leader);
        for (size_t i = 0; i < sysvar_count; i++)
            if (sysvar_isptr(sysvar_types[i]) && config_buf.c.vars[i].v_offset)
                config_buf.c.vars[i].v_offset += padding;
        config_buf.c.length += padding;
    }
    do_update_config = true;
}

static void partial(enum sysvar_enum first, sysvar_t value)
{
    sysvar_t old = sysvar_val[first];
    sysvar_val[first] = value;
    size_t size = sizeof config_buf;
    assert(sysvar_marshall(first, 1, &config_buf, &size) == 1);
    sysvar_val[first] = old;
    do_update_config = true;
}

static void rejected(void)
{
    const char *before = getvar_str(config_abc_netserv_host);
    assert(!update_config() && !do_update_config);
    assert(getvar_str(config_abc_netserv_host) == before);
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
    partial(status_hostname, (sysvar_t){ .v_str = "partial status" });
    assert(!update_config());
    assert(!strcmp(getvar_str(status_hostname), "partial status"));
    assert(!strcmp(getvar_str(config_abc_netserv_host), "other"));
    partial(config_abc_netserv_host, (sysvar_t){ .v_str = "partial host" });
    assert(update_config());
    assert(!strcmp(getvar_str(config_abc_netserv_host), "partial host"));
    assert(!strcmp(getvar_str(status_hostname), "partial status"));

    incoming("invalid", 100, false, 0);
    config_buf.c.hash[0] ^= 1;
    rejected();
    incoming("invalid", 100, false, 0);
    config_buf.c.length = sizeof config_buf + 1;
    rejected();
    incoming("invalid", 100, false, 0);
    config_buf.c.count = UINT32_MAX;
    rejected();
    incoming("invalid", 100, false, 0);
    config_buf.c.first = sysvar_count + 1;
    config_buf.c.count = 0;
    rejected();
    incoming("invalid", 100, false, 0);
    config_buf.c.vars[config_abc_netserv_host].v_offset =
        sizeof config_buf.c - 1;
    rejected();
    incoming("invalid", 100, false, 0);
    config_buf.c.vars[config_abc_netserv_host].v_offset = config_buf.c.length;
    rejected();
    partial(config_abc_netserv_host, (sysvar_t){ .v_str = "no terminator" });
    config_buf.c.length--;
    rejected();
    const uint8_t mac[6] = {1, 2, 3, 4, 5, 6};
    partial(status_net_ap_mac, (sysvar_t){ .v_mac = mac });
    config_buf.c.length--;
    rejected();
    partial(status_net_ap_mac, (sysvar_t){ .v_mac = mac });
    assert(!update_config() && !memcmp(sysvar_val[status_net_ap_mac].v_mac,
                                      mac, sizeof mac));
    assert(!strcmp(getvar_str(config_abc_netserv_host), "partial host"));

    static char large[10001];
    memset(large, 'x', sizeof large - 1);
    partial(status_hostname, (sysvar_t){ .v_str = large });
    assert(!update_config() && !strcmp(getvar_str(status_hostname), large));
    partial(config_abc_netserv_host, (sysvar_t){ .v_str = large });
    rejected();
    assert(!strcmp(getvar_str(status_hostname), large));

    size_t size = sizeof(struct sysvar_header) - 1;
    assert(!sysvar_marshall(sysvar_null, sysvar_count, &config_buf, &size));
    assert(!size);
    size = sizeof config_buf;
    assert(!sysvar_marshall(sysvar_count, 1, &config_buf, &size) && !size);
    size = sizeof config_buf.c + sizeof(sysvar_val);
    size_t sent = sysvar_marshall(sysvar_null, sysvar_count, &config_buf, &size);
    assert(sent < sysvar_count && config_buf.c.count == sent);
    assert(sysvar_unmarshall(&config_buf));
    puts("PASS: unchanged configuration/status-only updates do not reset devices; string edits and resets still apply");
    puts("PASS: offset marshalling, partial ranges, retained strings, bounds, hash and truncated payloads");
    return 0;
}
