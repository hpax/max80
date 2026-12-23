/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "compiler.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <arpa/inet.h>

static int inet_ntop_ip4(size_t size, const uint8_t * restrict ip,
			 char * restrict dst)
{
    return snprintf(dst, size, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
}

static bool ip6_use_ip4_tail(unsigned int nz, const void *ip6)
{
    union aw {
	uint8_t  b[16];
	uint16_t w[8];
	uint32_t l[4];
    };
    const union aw *a = (const union aw *)ip6;

    nz &= 0x3f;			/* Filter out the actual IPv4 tail */

    if (nz == 0x20 && a->w[5] == 0xffff)	/* RFC 4291 */
	return true;
    if (!nz && ntohl(a->l[3]) > 1)		/* RFC 4291 */
	return true;
    if (nz == 0x07 && a->l[0] == htonl(0x64ff9b) && a->w[2] == htons(1))
	return true;				/* RFC 8215 */
    if ((a->l[2] & ~htonl(0x02000000)) == htonl(0x5efe))
	return true;				/* RFC 5214 */

    return false;
}

static int inet_ntop_ip6(size_t size, const uint16_t * restrict ip6,
			 char * restrict dst)
{
    int zeros = 0;
    int zpos  = 0;
    int mostzeros = 0;
    int mostzpos  = 0;
    unsigned int nz = 0;

    for (int i = 0; i < 8; i++) {
	if (ip6[i]) {
	    nz |= 1 << i;
	    zeros = 0;
	    zpos = i + 1;
	} else {
	    zeros++;
	    if (zeros > mostzeros) {
		mostzeros = zeros;
		mostzpos  = zpos;
	    }
	}
    }

    if (mostzeros < 2)
	mostzpos = -1;		/* RFC 5952 rule */

    bool ip4_tail = ip6_use_ip4_tail(nz, ip6);

    int len = 0;
    int ssize = size;
    size_t left = size;
    bool needcolon = false;
    int top = ip4_tail ? 6 : 8;

    for (int i = 0; i < top; i++) {
	size_t left = Max(ssize - len, 0);
	char *p = dst + len;
	if (i == mostzpos) {
	    len += 2;
	    strncpy(p, "::", left);
	    i += mostzeros - 1;
	    needcolon = false;
	    continue;
	}
	if (needcolon) {
	    len++;
	    if (left) {
		*p++ = ':';
		left--;
	    }
	}
	len += snprintf(p, left, "%x", ntohs(ip6[i]));
	needcolon = true;
    }

    if (ip4_tail) {
	size_t left = Max(ssize - len, 0);
	char *p = dst + len;

	if (needcolon) {
	    len++;
	    if (left) {
		*p++ = ':';
		left--;
	    }
	}
	len += inet_ntop_ip4(left, (const uint8_t *)&ip6[6], p);
    }

    return len;
}

const char *inet_ntop(int af, const void * restrict src,
		      char * restrict dst, socklen_t size)
{
    socklen_t len;

    switch (af) {
    case AF_INET:
	len = inet_ntop_ip4(size, (const uint8_t *)src, dst);
	break;
    case AF_INET6:
	len = inet_ntop_ip6(size, (const uint16_t *)src, dst);
	break;
    default:
	errno = EAFNOSUPPORT;
	return NULL;
    }

    if (likely(len < size))
	return dst;

    errno = ENOSPC;
    return NULL;
}

static int inet_pton_ip4(uint8_t * restrict ip, const char * restrict src)
{
    int i = 0;

    while (1) {
	char c = *src++;
	unsigned int v = c - '0';
	unsigned int d;

	if (v >= 10)
	    return 0;
	while ((d = (c = *src) - '0') < 10) {
	    v = v * 10 + d;
	    if (v > 255)
		return 0;	/* Overflow! */
	    src++;
	}
	ip[i++] = v;
	if (i >= 4)
	    break;
	if (*src++ != '.')
	    return 0;
    }

    return *src == '\0';
}

static int hexdigit(unsigned char c)
{
    unsigned int v;

    v = c - '0';
    if (v < 10)
	return v;

    c |= 0x20;
    v = c - 'a';
    if (v < 6)
	return v + 10;

    return -1;
}

static int inet_pton_ip6(uint8_t * restrict ip, const char * restrict src)
{
    const char *end = strchr(src, '\0');
    const char *ip4tail = src;
    const char *p;

    for (p = end - 1; p >= src; p--) {
	if (*p == ':') {
	    ip4tail = p + 1;
	    break;
	}
    }

    int try_ip4 = inet_pton_ip4(ip+12, ip4tail);
    int words;

    if (try_ip4 == 1) {
	/* The suffix is a valid IPv4 address */
	words = 6;
	if (ip4tail < src+2) {
	    /* It is plain IPv4 address */
	    src = "::ffff";
	    end = src + 6;
	} else if (ip4tail[-2] == ':') {
	    /* :: immediately before IPv4 tail */
	    end = ip4tail;
	} else {
	    /* Drop the terminal single colon */
	    end = ip4tail - 1;
	}
    } else {
	words = 8;
    }

    /* Scan for :: */
    int cc = 0;
    bool hexed;
    int i = 0;			/* Number of hex digits processed */
    bool colon = false;		/* After : */
    uint16_t *ip6 = (uint16_t *)ip;

    p = src;

    while (p < end) {
	char c = *p++;
	int d;

	if (unlikely(i >= words))
	    return 0;		/* Too many entries */

	if (c == ':') {
	    if (p >= end)
		return 0;	/* Trailing : */
	    if (*p == ':') {
		/* :: */
		p++;
		if (cc)
		    return 0;	/* Multiple :: */
		if (p < end && *p == ':')
		    return 0;	/* ::: */
		ip6[i++] = 0;	/* :: means at least one null chunk */
		cc = i;
	    } else if (!i) {
		return 0;	/* Leading : */
	    }
	} else {
	    int d = hexdigit(c);
	    if (d < 0)
		return 0;	/* Invalid hex character */

	    unsigned int v = d;
	    while ((d = hexdigit(*p)) >= 0) {
		p++;
		v = (v << 4) + d;
		if (v > 0xffff)
		    return 0;	/* Overflow */
	    }
	    ip6[i++] = htons(v);
	}
    }

    if (i == words)
	return 1;		/* Done! */

    if (unlikely(i > words))
	return 0;		/* Should not happen */

    if (!cc)			/* Can't expand :: if there is none */
	return 0;

    /* Expand :: */
    int j = words;
    while (i > cc)
	ip6[--j] = ip6[--i];
    while (j > cc)
	ip6[--j] = 0;

    return 1;
}

int inet_pton(int af, const char * restrict src, void * restrict dst)
{
    switch (af) {
    case AF_INET:
	return inet_pton_ip4(dst, src);
    case AF_INET6:
	return inet_pton_ip6(dst, src);
    default:
	errno = EAFNOSUPPORT;
	return -1;
    }
}
