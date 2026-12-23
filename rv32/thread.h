/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#ifndef _THREAD_H
#define _THREAD_H 1

#include <ctrap.h>
#include <sys.h>

#define THREAD_STACK_TOP		0
#define THREAD_STACK_TP		4
#define THREAD_STACK_SIZE	8

#define TCB_STACK		-20 /* Top of stack for this thread */
#define TCB_MEPC		-16
#define TCB_RESUME		-12
#define TCB_BLOCKER		 -8
#define TCB_BLKTYPE		 -4
#define TCB_SIZE		 24

#define _BLOCK_UNBLOCKED	  0
#define _BLOCK_SEMAPHORE	 (CTRAP_BLOCK_SEM      + MCAUSE_TRAP)
#define _BLOCK_MUTEX		 (CTRAP_BLOCK_MUTEX    + MCAUSE_TRAP)
#define _BLOCK_NOTIFIER		 (CTRAP_BLOCK_NOTIFIER + MCAUSE_TRAP)

#ifndef __ASSEMBLER__

#include <riscv.h>
#include <stdint.h>

struct thread_tcb {
    uintptr_t __resv1;
    void *stack;	     /* top of stack */
    uintptr_t mepc;	     /* mepc for sleeping task */
    void (*resume)(void);    /* kernel routine to run on wakeup */
    uint32_t *blocker_obj;   /* blocking object waiter mask pointer */
    uint8_t blocker_type;    /* blocking object type (MCAUSE) */
    uint8_t __resv2[3];
};

_Static_assert(sizeof(struct thread_tcb) == TCB_SIZE,
	       "TCB_SIZE doesn't match the size of struct thread_tcb");

struct thread_stack {
    void *top;
    struct thread_tcb *tp;	/* The TCB is at "tp - 1" */
};
_Static_assert(sizeof(struct thread_stack) == THREAD_STACK_SIZE,
	       "THREAD_STACK_SIZE doesn't match struct thread_stack");
extern const struct thread_stack ___thread_stacks[MAX_THREAD + 1];

extern int32_t ___runnable;

typedef __preserve_none void (*thread_init_func)(void *);

void launch_thread(unsigned int id, thread_init_func func, void *pvt);
__preserve_most void irq_wake_main(void);
void wait_main_event(void);

typedef unsigned int task_t;

/* Gives the current thread number, even in the kernel */
__always_inline __constfunc task_t this_thread(void)
{
    return csrr(pa.user_context);
}

/* Gives the current thread number in user mode, or 0 in system mode */
__always_inline __constfunc task_t this_context(void)
{
    return csrr(pa.sys_context);
}

/* Return true if in user mode */
__always_inline __constfunc bool in_user_mode(void)
{
    return this_context() >= MIN_THREAD;
}

/* Get the TCB pointer from the current user task, even in system mode */
__always_inline __purefunc struct thread_tcb *current_tcb(void)
{
    struct thread_tcb *tp;
    asm("pa.add.xu %0, tp, %1" : "=r" (tp) : "i" (-TCB_SIZE));
    return tp;
}

/* Forcibly update the current thread pointer in system mode */
__always_inline void __get_user_tp(void)
{
    asm volatile("add.xu tp, tp, zero" : : : "memory");
}

/* Get the thread tp for another thread: tp points to the end of the TCB */
__always_inline __constfunc struct thread_tcb *thread_tp(task_t id)
{
    return ___thread_stacks[id].tp;
}

/* Get the thread TCB pointer for another thread */
__always_inline __constfunc struct thread_tcb *thread_tcb(task_t id)
{
    return thread_tp(id) - 1;
}

/* Get the tp offset for a thread_local symbol */
#define tpoffset(sym)				\
    ({						\
	intptr_t offset;			\
	asm("la %0, " #sym : "=r" (offset));	\
	offset;					\
    })

#endif /* __ASSEMBLER__ */

#endif /* _THREAD_H */
