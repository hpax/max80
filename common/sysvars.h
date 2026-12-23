/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#ifndef SYSVARS_H
#define SYSVARS_H

#include <stddef.h>
#include <stdbool.h>
#include <inttypes.h>

#ifdef ESP_PLATFORM
# include <lwip/sockets.h>
#else
# include <arpa/inet.h>		/* For INET*_ADDRSTRLEN */
#endif

#ifndef extern_c
# ifdef __cplusplus
#  define extern_c extern "C"
# else
#  define extern_c extern
# endif
#endif

typedef union sysvar_value {
    bool v_bool;
    long int v_int;
    unsigned long int v_uint;
    const char *v_str;
    const char *v_tz;		/* Timezone */
    uint32_t v_ip;		/* IPv4 address */
    const uint8_t *v_ip6;	/* IPv6 address */
    const uint8_t *v_mac;	/* MAC address */
    void *v_ptr;
    size_t v_offset;
} sysvar_t;

struct sysvar_ops;
typedef const struct sysvar_ops *sysvar_type_t;
struct sysvar_ops {
    bool (*set)(sysvar_type_t, sysvar_t *, sysvar_t);
    /* bool (*unset)(sysvar_type_t, sysvar_t *); - not used */
    const char * (*tostr)(sysvar_type_t, sysvar_t, char *);
    bool (*fromstr)(sysvar_type_t, sysvar_t *, const char *);

    /* Called after set or fromstr; bool = isset */
    void (*update)(sysvar_type_t, sysvar_t, bool);

    /* If pointer, return size of data if variable */
    size_t (*get_datasize)(sysvar_type_t, sysvar_t);
    /* data size if get_datasize == NULL */
    size_t datasize;

    /* Minimal buffer size for string if needed */
    size_t buflen;
};

#define SYSVAR_DATASIZE_VARIABLE	((size_t)(-1))

#define SYSVAR_NULLTYPE NULL
#define SYSVAR_TYPE(x) (&sysvar ## x ## _ops)
#define SYSVAR_DEFTYPE(t) \
    extern_c const struct sysvar_ops sysvar ## t ## _ops;
extern_c const char sysvar_nullbuf[];
#define SYSVAR_NULLBUF	((const void *)sysvar_nullbuf)
#include "sysvars_gen.h"

/* The network device and its TCP service share the enable setting. */
#define config_abc_netdev_enable config_abc_netserv_enable

typedef struct sysvar_namespace {
    const char *name;
    enum sysvar_enum first;
} sysvar_ns_t;

extern_c const sysvar_ns_t sysvar_ns[(size_t)sysvar_nscount+1];
extern_c enum sysvar_enum sysvar_changed;
extern_c bool sysvar_print_updates;

/* String buffer sizes needed as a maximum to represent some data types */
#define BOOL_BUFLEN 2
#define INT_BUFLEN  (3*sizeof(unsigned long)+2)
#define UINT_BUFLEN INT_BUFLEN
#define IP_BUFLEN   INET_ADDRSTRLEN
#define IP6_BUFLEN  INET6_ADDRSTRLEN
#define MAC_BUFLEN  (3*6)

typedef union sysvar_cbuf {
    char c_bool[BOOL_BUFLEN];
    char c_int[INT_BUFLEN];
    char c_uint[UINT_BUFLEN];
    char c_ip[IP_BUFLEN];
    char c_ip6[IP6_BUFLEN];
    char c_mac[MAC_BUFLEN];
    uint32_t w[1];		/* Force padding/alignment */
} sysvar_cbuf_t;

/* The largest of the above rounded up to a multiple of 4 */
#define SYSVAR_BUFLEN	sizeof(sysvar_cbuf_t)

/* Marshalled data buffer header */
struct sysvar_header {
    uint8_t hash[sizeof(SYSVAR_HASH)];
    uint32_t length;		/* Including the header */
    uint32_t first, count;	/* Start and count of transmitted variables */
    sysvar_t vars[];
};

extern_c sysvar_t getvar(size_t var);
extern_c bool setvar(size_t var, sysvar_t val);
extern_c bool unsetvar(size_t var);
extern_c const char *getvar_tostr(size_t var);
extern_c const char *getvar_tostr_r(size_t var, char *buf);
extern_c bool setvar_fromstr(size_t var, const char *str);
extern_c void sysvar_init(void);
extern_c void sysvar_reset(size_t ns);
extern_c size_t sysvar_find(size_t ns, const char *name);
extern_c size_t sysvar_marshall(enum sysvar_enum first, size_t count,
				void *buf, size_t *buflen);
static inline bool sysvar_isptr(sysvar_type_t type)
{
    return type && !!type->datasize;
}
inline size_t sysvar_datasize(sysvar_type_t type, sysvar_t val)
{
    if (!type || !val.v_ptr)
	return 0;

    if (type->datasize != SYSVAR_DATASIZE_VARIABLE) {
	/*
	 * A NULL pointer needs no data space; if this is not a pointer
	 * it doesn't matter; type->datasize = 0 either way.
	 */
	return val.v_ptr ? type->datasize : 0;
    }

    return type->get_datasize(type, val);
}

/* Type-specific definitions/getters/setters */
/* Note that t contains a leading underscore to avoid bool/_Bool issues */

#define const_assert(cond, str)					     \
    do {							     \
	extern void fail(void) __attribute__((error(str)));	     \
	if (__builtin_constant_p(cond) && !(cond))		     \
	    fail();						     \
    } while (0)

#define TRY_ASSERT_TYPE(var,t)						\
    const_assert(sysvar_type(var) == SYSVAR_TYPE(t),			\
	"invalid type for sysvar " #var)

#define SYSVAR_MKTYPE(t,c_type)						\
    static inline c_type getvar ## t (size_t var)			\
    {									\
	TRY_ASSERT_TYPE(var,t);						\
	/* If var is constant and >= sysvar_count, TRY_ASSERT_TYPE() fails */ \
	if (__builtin_constant_p(var < (size_t)sysvar_count))		\
	    return sysvar_val[var].v ## t;				\
	return getvar(var).v ## t ;					\
    }									\
    static inline bool setvar ## t (size_t var, c_type v)		\
    {									\
	sysvar_t vv;							\
	TRY_ASSERT_TYPE(var,t);						\
	vv.v ## t = v;							\
	return setvar(var, vv);						\
    }

SYSVAR_MKTYPE(_bool, bool);
SYSVAR_MKTYPE(_int, long int);
SYSVAR_MKTYPE(_uint, unsigned long int);
SYSVAR_MKTYPE(_str, const char *);
SYSVAR_MKTYPE(_tz, const char *);
SYSVAR_MKTYPE(_ip, uint32_t);
SYSVAR_MKTYPE(_ip6, const uint8_t *);
SYSVAR_MKTYPE(_mac, const uint8_t *);

#endif /* SYSVARS_H */
