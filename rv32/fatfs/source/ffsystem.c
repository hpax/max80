/* User-provided memory allocation hooks. RV32 mutex hooks are in fatfs.c. */

#include "ff.h"
#include <stdlib.h>

#if FF_USE_LFN == 3
void *ff_memalloc(UINT msize)
{
    return malloc((size_t)msize);
}

void ff_memfree(void *mblock)
{
    free(mblock);
}
#endif
