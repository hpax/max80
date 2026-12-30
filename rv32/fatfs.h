#ifndef MAX80_FATFS_H
#define MAX80_FATFS_H

#include "ff.h"

/* Serialize mount/unmount with file operations; do not call f_mount directly. */
FRESULT fatfs_mount(FATFS *fs, const TCHAR *path, BYTE opt);

#endif
