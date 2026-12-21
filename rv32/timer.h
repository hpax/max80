#ifndef _TIMER_H
#define _TIMER_H 1

#include <compiler.h>

struct timer_data;

/* Return true to re-arm the timer */
typedef bool (*timer_callback_t)(struct timer_data *);

struct timer_data {
    uint64_t when;
    struct timer_data *next;
    timer_callback_t what;
    void *pvt;
};

static inline uint64_t timer_now(void)
{
    return read_timer(time);
}

void timer_init(void);
void add_timer(struct timer_data *tmr);
void delete_timer(struct timer_data *tmr);

#endif /* _TIMER_H */
