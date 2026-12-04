#ifndef _CTRAP_H
#define _CTRAP_H 1

/* Conditional trap codes */
#define CTRAP_YIELD		 0 /* Yield to higher priority thread */
#define CTRAP_BLOCK_SEM		 1 /* Block on semaphore */
#define CTRAP_BLOCK_MUTEX	 2 /* Block on mutex */
#define CTRAP_SCHEDULE		 3 /* Just trigger a reschedule */
#define CTRAP_ASSERT		29 /* assert() failed */
#define CTRAP_KILL		30 /* The current thread died */
#define CTRAP_DIE		31 /* The entire system died */

#endif
