#include <common.h>
#include <ioregs.h>
#include <sys.h>
#include <timer.h>
#include <riscv.h>

__sbss static struct timer_data *head;

static __hot __noinline void arm_timer(void)
{
    if (unlikely(!head)) {
	TIMER_ENABLE = 0;
	return;
    }

    uint64_t now   = read_timer(time);
    uint64_t when  = head->when;
    int64_t  delta = when - now;

    if (delta < 0)
	when = now;
    else if (delta > INT_MAX)
	when = now + INT_MAX;

    TIMER_DEADLINE = when;
    TIMER_ENABLE   = 1;
    unmask_irq(TIMER_IRQ);
}

void timer_init(void)
{
    mask_irq(TIMER_IRQ);
    TIMER_ENABLE = 0;
    head = NULL;
};

static void insert_timer(struct timer_data *tmr)
{
    struct timer_data **tp = &head;
    struct timer_data *t   = *tp;
    uint64_t when = tmr->when;

    while (t) {
	if (t->when > when)
	    break;
	tp = &t->next;
	t = *tp;
    }

    tmr->next = t;
    *tp = tmr;
}

void add_timer(struct timer_data *tmr)
{
    mask_irq(TIMER_IRQ);
    insert_timer(tmr);
    arm_timer();
}

void delete_timer(struct timer_data *tmr)
{
    mask_irq(TIMER_IRQ);

    struct timer_data **tp = &head;
    struct timer_data *t;

    while ((t = *tp) != tmr) {
	if (!t) {
	    arm_timer();
	    return;		/* Timer not in list */
	}
	tp = &t->next;
    }
    *tp = tmr->next;

    arm_timer();
}

IRQHANDLER(timer,0) {
    uint64_t now = timer_now();
    uint64_t again;
    struct timer_data *t;

    while ((t = head)) {
	if (t->when > now)
	    break;

	head = t->next;
	if (t->what(t))
	    insert_timer(t);
    }

    arm_timer();
}
