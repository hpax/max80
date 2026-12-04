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

#if __STDC_VERSION__ < 202311L
#define auto __auto_type
#endif

#define ARRAY_END(__x)	((__x) + ARRAY_SIZE(__x))
#define array_foreach(__iter, __array)		       \
    for (auto __iter = &(__array)[0];	       \
	 __iter < ARRAY_END(__array); __iter++)

#endif /* _MACROS_H */
