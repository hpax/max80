#ifndef _PICOS_LOCK_H
#define _PICOS_LOCK_H

ticks_t __block_thread_common(int32_t *waitersp, uint8_t block_type);
ticks_t __unblock_waiters(int32_t *waitersp);

#endif
