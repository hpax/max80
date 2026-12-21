#ifndef _CTRAP_H
#define _CTRAP_H 1

/* Conditional trap codes */
#define CTRAP_SCHEDULE		 0 /* Just trigger a reschedule */
#define CTRAP_YIELD		 1 /* Yield to higher priority thread */
#define CTRAP_BLOCK_SEM		 2 /* Block on sem_down() */
#define CTRAP_BLOCK_RMUTEX	 3 /* Block on rmutex_get() */
#define CTRAP_BLOCK_NOTIFIER	 4 /* Block on notifier_wait() */

#define CTRAP_FAILURE_MIN	29 /* CTRAP values above this are fatal */
#define CTRAP_BAD_RMUTEX_PUT	29 /* rmutex_put() of a non-owned rmutex */
#define CTRAP_ASSERT		30 /* assert() failed */
#define CTRAP_DIE		31 /* Everything went wrong */

#endif
