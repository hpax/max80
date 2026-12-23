/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#ifndef _ARPA_INET_H
#define _ARPA_INET_H 1

#include "common.h"

/* Matches esp32/lwip */
#define AF_UNSPEC  0
#define AF_INET	   2
#define AF_INET6  10

#define INET_ADDRSTRLEN		16
#define INET6_ADDRSTRLEN	(5*6+INET_ADDRSTRLEN)

typedef uint32_t socklen_t;

#define htons(x)	__builtin_bswap16(x)
#define ntohs(x)	__builtin_bswap16(x)
#define htonl(x)	__builtin_bswap32(x)
#define ntohl(x)	__builtin_bswap32(x)
#define htonq(x)	__builtin_bswap64(x)
#define ntohq(x)	__builtin_bswap64(x)

const char *inet_ntop(int af, const void *src, char *dst, socklen_t size);
int inet_pton(int af, const char *src, void *dst);

#endif /* _ARPA_INET_H */
