#ifndef FW_H
#define FW_H

#include <stddef.h>
#include <stdint.h>

#define likely(x)	__builtin_expect(!!(x), 1)
#define unlikely(x)	__builtin_expect(!!(x), 0)

extern void __attribute__((noreturn)) _die(void);

extern const uint8_t _end[];
extern void *_sbrk(size_t);

extern int disk_init(void);

#endif /* FW_H */
