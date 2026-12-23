/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
/*
 * Marshall sysvars into a buffer to be sent to the FPGA.
 */

#include "common.h"
#include "sysvars.h"
#include <stdio.h>

/*
 * Marshall a set or subset of sysvar entries into a buffer
 * for use by another CPU (for which the address to said buffer
 * might differ from what this CPU uses.)
 *
 * Returns the number of entries successfully marshalled. Pointers are
 * marshalled to the start of the header; NULL is represented by 0.
 *
 * On return, *buflen is adjusted to the number of bytes actually used.
 */
size_t sysvar_marshall(enum sysvar_enum first, size_t count,
		       void *buf, size_t *buflen)
{
    static const size_t align_mask = 3; /* 32-bit alignment */
    size_t bytes;
    char *bufp = buf;
    struct sysvar_header *hdr = buf;

    size_t bufsize = *buflen;
    *buflen = 0;
    if ((size_t)first > sysvar_count || count > sysvar_count - (size_t)first ||
	bufsize < sizeof(*hdr))
	return 0;

    bytes = count * sizeof(sysvar_t) + sizeof(*hdr);
    if (bufsize < bytes) {
	/* Only space for a partial result */
	count = (bufsize - sizeof(*hdr)) / sizeof(sysvar_t);
	bytes = count * sizeof(sysvar_t) + sizeof(*hdr);
    }

    memcpy(&hdr->hash, SYSVAR_HASH, sizeof(SYSVAR_HASH));
    hdr->first = first;
    hdr->count = count;

    sysvar_t *vp = hdr->vars;
    const sysvar_t *v = &sysvar_val[first];
    const sysvar_type_t *t = &sysvar_types[first];
    size_t ok = 0;

    while (count--) {
	sysvar_t vv = *v++;
	sysvar_type_t type = *t++;
	size_t dsize = sysvar_datasize(type, vv);
	/* If dsize == 0, this is either not a pointer or it is NULL */
	if (dsize) {
	    size_t adj_bytes = (bytes + align_mask) & ~align_mask;
	    if (adj_bytes > bufsize || dsize > bufsize - adj_bytes)
		break;		/* Insufficient buffer space */
	    char *dp = bufp + adj_bytes;
	    memcpy(dp, vv.v_ptr, dsize);
	    vv.v_offset = adj_bytes;
	    bytes = adj_bytes + dsize;
	}
	*vp++ = vv;
	ok++;
    }

    hdr->count = ok;
    hdr->length = *buflen = bytes;
    return ok;
}
