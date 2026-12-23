/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#ifndef _IPADDR_H
#define _IPADDR_H 1
#include <stddef.h>

#define AF_INET	  2
#define AF_INET6 10

/* Dummy functions that aren't actually used (yet) */

static inline const char *
inet_ntop(int af, const void *src, char *dst, int size)
{
    (void)af;
    (void)src;
    if (size > 0)
	dst[0] = '\0';
    return NULL;
}

static inline int inet_pton(int af, const char *src, void *dst)
{
    (void)af;
    (void)src;
    (void)dst;
    return 0;
}

#endif /* _IPADDR_H */
