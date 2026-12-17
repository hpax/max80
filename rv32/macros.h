#ifndef _MACROS_H
#define _MACROS_H 1

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdnoreturn.h>

#define __unreachable()		__builtin_unreachable()
#define __likely(x)		__builtin_expect(!!(x), 1)
#define __unlikely(x)		__builtin_expect(!!(x), 0)

#define __hot			__attribute__((__hot__))
#define __cold			__attribute__((__cold__))
#define __constfunc		__attribute__((__const__))
#define __purefunc		__attribute__((__pure__))
#define __section(x)		__attribute__((__section__(x)))

#endif /* _MACROS_H */
