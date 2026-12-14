#include <semaphore.h>
#include "lock.h"

__preserve_most extern inline bool sem_try_down(sem_t *sem);
__preserve_most extern inline ticks_t sem_down(sem_t *sem);
