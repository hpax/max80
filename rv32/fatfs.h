#ifndef MAX80_FATFS_H
#define MAX80_FATFS_H

#include "ff.h"

/*
 * Serialize mount/unmount with file operations on the single MAX80 volume;
 * do not call f_mount directly. Returns FR_TIMEOUT if the lock cannot be
 * acquired. Existing file/directory objects are invalidated by remounting;
 * callers must close/sync them before deliberately replacing the mount.
 */
FRESULT fatfs_mount(FATFS *fs, const TCHAR *path, BYTE opt);

#endif
