/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "common.h"
#include "config.h"
#include "console.h"
#include "io.h"
#include <string.h>

__dram_bss configbuf_t config_buf;

volatile bool do_update_config;
bool _configured;

/*
 * Unmarshall a buffer. Return true if successful, false if broken.
 */
static bool
sysvar_unmarshall(configbuf_t * const buf)
{
    if (memcmp(buf->c.hash, SYSVAR_HASH, sizeof(SYSVAR_HASH)))
	return false;

    const size_t len = buf->c.length;
    if (len < sizeof(buf->c) || len > sizeof(*buf))
	return false;

    const size_t first = buf->c.first;
    if (first > sysvar_count || buf->c.count > sysvar_count - first)
	return false;
    const size_t end = first + buf->c.count;

    const size_t leader = sizeof(buf->c) + buf->c.count*sizeof(sysvar_t);
    if (len < leader)
	return false;

    for (size_t i = first; i < end; i++) {
	sysvar_type_t type = sysvar_types[i];
	if (sysvar_isptr(type)) {
	    sysvar_t * const var = &buf->c.vars[i - first];
	    size_t offset = var->v_offset;
	    if (!offset)
		continue;	/* NULL pointer */
	    if (offset < leader || offset >= len)
		return false;	/* Pointer out of range */
	    sysvar_t value = { .v_ptr = buf->data + offset };
	    /* Variable-sized types are NUL-terminated strings. */
	    if (type->datasize == SYSVAR_DATASIZE_VARIABLE &&
		!memchr(value.v_ptr, 0, len - offset))
		return false;
	    if (sysvar_datasize(type, value) > len - offset)
		return false;
	}
    }
    for (size_t i = first; i < end; i++) {
	sysvar_t *var = &buf->c.vars[i - first];
	if (sysvar_isptr(sysvar_types[i]) && var->v_offset)
	    var->v_ptr = buf->data + var->v_offset;
    }
    return true;
}

/*
 * Compare a configuration in a new buffer with the existing values.
 */
static bool config_changed(const configbuf_t * const buf)
{
    size_t end = buf->c.first + buf->c.count;
    if (end > (size_t)sysvar_ns[sysvar_ns_status].first)
	end = sysvar_ns[sysvar_ns_status].first;
    size_t first = buf->c.first;
    if (first < (size_t)sysvar_ns[sysvar_ns_config].first)
	first = sysvar_ns[sysvar_ns_config].first;
    for (size_t i = first; i < end; i++) {
	const sysvar_t *current = &sysvar_val[i];
	const sysvar_t *incoming = &buf->c.vars[i - buf->c.first];
	sysvar_type_t t = sysvar_types[i];
	if (sysvar_isptr(t)) {
	    size_t isize = sysvar_datasize(t, *incoming);
	    size_t csize = sysvar_datasize(t, *current);
	    if (isize != csize ||
		(isize && memcmp(current->v_ptr, incoming->v_ptr, isize)))
		return true;
	} else if (memcmp(current, incoming, sizeof *current)) {
	    return true;
	}
    }
    return false;
}

/* Repack all live pointers so partial updates cannot overwrite other fields. */
static bool save_config(const configbuf_t *buf)
{
    static __dram_bss union {
	sysvar_t values[sysvar_count];
	char data[CONFIG_BUFSIZE];
    } saved[2];
    static unsigned int active;
    unsigned int next = active ^ 1;
    size_t bytes = sizeof(sysvar_val);
    for (size_t i = 0; i < sysvar_count; i++) {
	sysvar_t value = sysvar_val[i];
	if (i >= buf->c.first && i - buf->c.first < buf->c.count)
	    value = buf->c.vars[i - buf->c.first];
	size_t size = sysvar_datasize(sysvar_types[i], value);
	if (size) {
	    bytes = (bytes + 3) & ~(size_t)3;
	    if (bytes > sizeof(saved[next]) || size > sizeof(saved[next]) - bytes)
		return false;
	    void *dst = saved[next].data + bytes;
	    memcpy(dst, value.v_ptr, size);
	    value.v_ptr = dst;
	    bytes += size;
	}
	saved[next].values[i] = value;
    }
    memcpy(sysvar_val, saved[next].values, sizeof(sysvar_val));
    memset(sysvar_isset + buf->c.first, 1, buf->c.count);
    active = next;
    return true;
}

bool update_config(void)
{
    do_update_config = false;

    con_puts("esp: Configuration received: ");

    if (!sysvar_unmarshall(&config_buf)) {
	con_puts("invalid\n");
	return false;
    }

    bool changed = !_configured || config_changed(&config_buf);

    if (!save_config(&config_buf)) {
	con_puts("too large\n");
	return false;
    }

    /* Clear the header before next run */
    memset(&config_buf.c, 0, sizeof config_buf.c);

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
