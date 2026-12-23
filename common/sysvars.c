/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "common.h"
#include "sysvars.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#ifdef ON_FPGA
# include <ipaddr.h>
#else
# include <lwip/sockets.h>
#endif

bool sysvar_print_updates;

#ifndef DEBUG
# ifdef ON_FPGA
#  define DEBUG 0
# else
#  define DEBUG sysvar_print_updates
# endif
#endif

/*
 * Zero-filled buffer big enough for ip6 or mac
 */
const char sysvar_nullbuf[SYSVAR_BUFLEN] __attribute__((aligned(4)));

/*
 * General helpers
 */
static bool sysvar_ptr_fromdata(size_t len, sysvar_t *to, const void *from)
{
    void *tp;

    if (!from || !len) {
	to->v_ptr = NULL;
	return true;
    }

    tp = malloc(len);
    if (!tp)
	return false;

    to->v_ptr = memcpy(tp, from, len);
    return true;
}
static bool sysvar_ptr_set(sysvar_type_t type, sysvar_t *to, sysvar_t from)
{
    return sysvar_ptr_fromdata(sysvar_datasize(type, from), to, from.v_ptr);
}

/*
 * type bool
 */
static const char *
sysvar_bool_tostr(sysvar_type_t type, sysvar_t from, char *buf)
{
    (void)type;
    buf[0] = '0' + from.v_bool;
    buf[1] = '\0';
    return buf;
}
static bool
sysvar_bool_fromstr(sysvar_type_t type, sysvar_t *to, const char *from)
{
    (void)type;
    char c = from[0] | 0x20;
    switch (c) {
    case '1':
    case 't':
    case 'y':
    case 'j':
    case 's':
	to->v_bool = true;
	return true;
    case ' ':			/* Blank or null */
    case '0':
    case 'f':
    case 'n':
	to->v_bool = false;
	return true;
    default:
	return false;
    }
}
const struct sysvar_ops sysvar_bool_ops = {
    .tostr = sysvar_bool_tostr,
    .fromstr = sysvar_bool_fromstr,
    .buflen = BOOL_BUFLEN
};

/*
 * type int
 */
static const char *
sysvar_int_tostr(sysvar_type_t type, sysvar_t from, char *buf)
{
    (void)type;
    snprintf(buf, INT_BUFLEN, "%ld", from.v_int);
    return buf;
}
static bool
sysvar_int_fromstr(sysvar_type_t type, sysvar_t *to, const char *from)
{
    (void)type;
    char *ep;
    long v = strtol(from, &ep, 0);
    if (ep == from || *ep)
	return false;
    to->v_int = v;
    return true;
}
const struct sysvar_ops sysvar_int_ops = {
    .tostr = sysvar_int_tostr,
    .fromstr = sysvar_int_fromstr,
    .buflen = INT_BUFLEN
};

/*
 * type uint
 */
static const char *
sysvar_uint_tostr(sysvar_type_t type, sysvar_t from, char *buf)
{
    (void)type;
    snprintf(buf, UINT_BUFLEN, "%lu", from.v_uint);
    return buf;
}
static bool
sysvar_uint_fromstr(sysvar_type_t type, sysvar_t *to, const char *from)
{
    (void)type;
    char *ep;
    unsigned long v = strtoul(from, &ep, 0);
    if (ep == from || *ep)
	return false;
    to->v_uint = v;
    return true;
}
const struct sysvar_ops sysvar_uint_ops = {
    .tostr = sysvar_uint_tostr,
    .fromstr = sysvar_uint_fromstr,
    .buflen = UINT_BUFLEN
};

/*
 * type str
 */
static const char *
sysvar_str_tostr(sysvar_type_t type, sysvar_t from, char *buf)
{
    (void)type;
    (void)buf;
    return from.v_str;
}
static bool
sysvar_str_fromstr(sysvar_type_t type, sysvar_t *to, const char *from)
{
    (void)type;
    if (!from) {
	to->v_str = NULL;
	return true;
    }
    return sysvar_ptr_fromdata(strlen(from)+1, to, from);
}
static size_t sysvar_str_get_datasize(sysvar_type_t type, sysvar_t val)
{
    (void)type;
    return strlen(val.v_str)+1;
}
const struct sysvar_ops sysvar_str_ops = {
    .set = sysvar_ptr_set,
    .tostr = sysvar_str_tostr,
    .fromstr = sysvar_str_fromstr,
    .get_datasize = sysvar_str_get_datasize,
    .datasize = SYSVAR_DATASIZE_VARIABLE
};

/*
 * type tz
 */
static void sysvar_tz_update(sysvar_type_t type, sysvar_t val, bool isset)
{
    (void)type;
    if (isset)
	setenv("TZ", val.v_tz, 1);
    else
	unsetenv("TZ");
    tzset();
}
const struct sysvar_ops sysvar_tz_ops = {
    .set = sysvar_ptr_set,
    .tostr = sysvar_str_tostr,
    .fromstr = sysvar_str_fromstr,
    .get_datasize = sysvar_str_get_datasize,
    .datasize = SYSVAR_DATASIZE_VARIABLE,
    .update = sysvar_tz_update,
};

/*
 * type ip
 */
static const char *
sysvar_ip_tostr(sysvar_type_t type, sysvar_t from, char *buf)
{
    (void)type;
    return inet_ntop(AF_INET, &from.v_ip, buf, IP_BUFLEN);
}
static bool
sysvar_ip_fromstr(sysvar_type_t type, sysvar_t *to, const char *str)
{
    (void)type;
    uint32_t ip;
    if (inet_pton(AF_INET, str, &ip) != 1)
	return false;

    to->v_ip = ip;
    return true;
}
const struct sysvar_ops sysvar_ip_ops = {
    .tostr = sysvar_ip_tostr,
    .fromstr = sysvar_ip_fromstr,
    .buflen = IP_BUFLEN
};

/*
 * type ip6
 */
static const char *
sysvar_ip6_tostr(sysvar_type_t type, sysvar_t from, char *buf)
{
    (void)type;
    return inet_ntop(AF_INET6, from.v_ip6, buf, IP6_BUFLEN);
}
static bool sysvar_ip6_fromstr(sysvar_type_t type, sysvar_t *to, const char *str)
{
    (void)type;
    uint64_t ip6[2];
    if (inet_pton(AF_INET6, str, ip6) != 1)
	return false;

    return sysvar_ptr_fromdata(128/8, to, &ip6);
}
const struct sysvar_ops sysvar_ip6_ops = {
    .set      = sysvar_ptr_set,
    .tostr    = sysvar_ip6_tostr,
    .fromstr  = sysvar_ip6_fromstr,
    .buflen   = IP6_BUFLEN,
    .datasize = 128/8
};

/*
 * type mac
 */
static const char *sysvar_mac_tostr(sysvar_type_t type, sysvar_t from, char *buf)
{
    (void)type;
    const uint8_t *m = from.v_mac;
    if (!m)
	m = SYSVAR_NULLBUF;

    snprintf(buf, MAC_BUFLEN, "%02x:%02x:%02x:%02x:%02x:%02x",
	     m[0], m[1], m[2], m[3], m[4], m[5]);
    return buf;
}
static bool sysvar_mac_fromstr(sysvar_type_t type, sysvar_t *to, const char *str)
{
    (void)type;
    if (!*str)
	return sysvar_ptr_fromdata(6, to, SYSVAR_NULLBUF);

    uint8_t m[6];
    for (int i = 0; i < 6; i++) {
	char *ep;
	unsigned long v = strtoul(str, &ep, 16);
	if (ep == str || *ep != (i == 5 ? '\0' : ':') || v > 255)
	    return false;
	str = ep + 1;
	m[i] = v;
    }
    return sysvar_ptr_fromdata(6, to, m);
}

const struct sysvar_ops sysvar_mac_ops = {
    .set      = sysvar_ptr_set,
    .tostr    = sysvar_mac_tostr,
    .fromstr  = sysvar_mac_fromstr,
    .buflen   = MAC_BUFLEN,
    .datasize = 6
};

/* --- General API functions: getters/setters, etc. --- */

/* Contains the lowest numbered sysvar changed; or sysvar_count if nothing */
enum sysvar_enum sysvar_changed;

sysvar_t getvar(size_t var)
{
    if (var >= (size_t)sysvar_count)
	return sysvar_defval[sysvar_null];

    return sysvar_val[var];
}

static bool do_setvar(size_t var, sysvar_t val, bool is_set)
{
    sysvar_type_t type = sysvar_types[var];
    sysvar_t *to = &sysvar_val[var];
    void *free_ptr = NULL;
    bool has_data = sysvar_isptr(type);

    if (has_data)
	free_ptr = to->v_ptr;

    if (DEBUG) {
	char tostr_buf[SYSVAR_BUFLEN];
	printf("%ssetvar %zu %s <- %s\n", is_set ? "" : "un",
	       var, sysvar_name[var],
	       notempty(type->tostr(type, val, tostr_buf)));
    }

    if (!type->set || (has_data && !val.v_ptr)) {
	sysvar_val[var] = val;
    } else {
	if (!type->set(type, to, val))
	    return false;
    }

    if (free_ptr)
	free(free_ptr);

    if (var < (size_t)sysvar_changed)
	sysvar_changed = (enum sysvar_enum)var;

    sysvar_isset[var] = is_set;
    if (type->update)
	type->update(type, *to, is_set);

    return true;
}

bool setvar(size_t var, sysvar_t val)
{
    if (var == sysvar_null || var >= (size_t)sysvar_count)
	return false;

    return do_setvar(var, val, true);
}
bool unsetvar(size_t var)
{
    if (var == sysvar_null || var >= (size_t)sysvar_count)
	return false;

    return do_setvar(var, sysvar_defval[var], false);
}
extern inline size_t sysvar_datasize(sysvar_type_t type, sysvar_t val);

/* --- Getters/setters converting to/from strings --- */

const char *getvar_tostr(size_t var)
{
    static char buf[SYSVAR_BUFLEN];
    return getvar_tostr_r(var, buf);
}

const char *getvar_tostr_r(size_t var, char *buf)
{
    if (var == sysvar_null || var >= (size_t)sysvar_count)
	return NULL;

    const struct sysvar_ops *type = sysvar_types[var];
    sysvar_t val = sysvar_val[var];

    if (sysvar_isptr(type) && !val.v_ptr)
	return "";

    return type->tostr(type, val, buf);
}

bool setvar_fromstr(size_t var, const char *str)
{
    if (var == sysvar_null || var >= (size_t)sysvar_count)
	return false;

    if (!str)
	return unsetvar(var);

    const struct sysvar_ops *type = sysvar_types[var];
    sysvar_t *to = &sysvar_val[var];
    void *free_ptr = NULL;

    if (type->datasize)
	free_ptr = to->v_ptr;

    if (DEBUG) {
	printf("setvar_fromstr %zu %s <- %s\n", var, sysvar_name[var], str);
    }

    /* A fromstr method is required */
    if (!type->fromstr(type, to, str))
	return false;

    if (free_ptr)
	free(free_ptr);

    if (var < (size_t)sysvar_changed)
	sysvar_changed = (enum sysvar_enum)var;

    sysvar_isset[var] = true;
    if (type->update)
	type->update(type, *to, true);

    return true;
}

/* --- Find the index of a specific variable --- */

static int string_ptr_compare(const void *a, const void *b)
{
    const char * const *aa = a;
    const char * const *bb = b;
    return strcmp(*aa, *bb);
}

size_t sysvar_find(size_t ns, const char *name)
{
    if (ns >= (size_t)sysvar_nscount)
	return 0;

    const sysvar_ns_t *nsi = &sysvar_ns[ns];
    const char * const *varname;
    const size_t count = nsi[1].first - nsi->first;

    varname = bsearch(&name, sysvar_name + nsi->first,
		      count, sizeof *sysvar_name,
		      string_ptr_compare);
    if (!varname)
	return 0;

    return varname - sysvar_name;
}

/* --- Initialization/reset to defaults --- */

void sysvar_reset(size_t ns)
{
    if (ns >= (size_t)sysvar_nscount)
	return;

    bool print_updates = sysvar_print_updates;

    enum sysvar_enum i;
    for (i = sysvar_ns[ns].first; i < sysvar_ns[ns+1].first; i++)
	unsetvar(i);

    sysvar_print_updates = print_updates;

    if (sysvar_changed < i)
	sysvar_changed = i;
}

void sysvar_init(void)
{
    sysvar_print_updates = false;

    for (enum sysvar_enum i = sysvar_null+1; i < sysvar_count; i++)
	unsetvar(i);

    sysvar_changed = sysvar_count;
}
