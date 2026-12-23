#ifndef CONFIG_H
#define CONFIG_H

#include "compiler.h"
#include "common.h"
#include "sysvars.h"
#include "confenum.h"

#define CONFIG_BUFSIZE 16384

typedef union configbuf {
    struct sysvar_header c;
    char data[CONFIG_BUFSIZE];
} configbuf_t;

extern configbuf_t config_buf;

extern volatile bool do_update_config;
extern bool _configured;
static inline bool configured(void)
{
    return _configured;
}
bool update_config(void);

#endif /* CONFIG_H */
