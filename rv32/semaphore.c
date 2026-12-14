#include <semaphore.h>
#include "lock.h"

extern inline bool sem_try_down(sem_t *sem);
extern inline ticks_t sem_down(sem_t *sem);
