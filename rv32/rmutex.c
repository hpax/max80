#include "common.h"
#include <sys.h>
#include <thread.h>
#include <macros.h>
#include <rmutex.h>

#include <myriscv/lrsc.h>

bool rmutex_try_get(rmutex_t *mtx)
{
    bool ok = true;
    int32_t oc = _lr_w(&mtx->owner_count);
    task_t me = this_thread();
    if (!oc)
	oc = me;
    else if ((oc & 31) == me)
	oc += 32;
    else
	ok = false;
    _sc_w(&mtx->owner_count, oc);
    return ok;
}
