#include "common.h"
#include "io.h"
#include "sys.h"
#include "console.h"
#include "esp.h"
#include "irq.h"

/* Don't mark no_return or gcc moves it to SDRAM */
IRQHANDLER(killed,0)
{
    /* Cannot use con_printf() here */
    const uint16_t *pcp;
    size_t mtval, mepc, mcause;
    size_t pc;

    asm volatile("csrr %0, mepc" : "=r" (mepc));
    pc = mepc & ~1;		/* Drop the length bit */
    pcp = (const uint16_t *)pc;

    con_puts(hotstr("ERROR 0x"));
    asm volatile("csrr %0, mcause" : "=r" (mcause));
    con_print_hex(mcause);
    con_puts(hotstr(" at 0x"));
    con_print_hex(pc);
    con_puts(hotstr(" (0x"));
    con_print_hex((pcp[1] << 16) + pcp[0]);
    con_puts(hotstr(")\nBad address: 0x"));
    asm volatile("csrr %0, mtval" : "=r" (mtval));
    con_print_hex(mtval);
    con_puts(hotstr(" task "));
    con_putc('0' + task);
    con_putc('\n');

    uint32_t uregs[32];
    debug_rdregs(uregs, task);

    for (int i = 0; i < 32; i += 8) {
	for (int j = 0; j < 8; j++) {
	    uint32_t v = uregs[i+j];
	    con_print_hex(v);
	    con_putc((j == 7) ? '\n' : ' ');
	}
    }

    con_flush();
    udelay(5000000);
    reset(SYS_RESET_SOFT);
}

/* Traps, unlike interrupts, are deadly if they are unexpected */
IRQHANDLER_DECL(trap,0) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,1) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,2) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,3) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,4) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,5) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,6) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,7) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,8) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,9) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,10) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,11) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,12) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,13) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,14) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,15) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,16) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,17) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,18) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,19) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,20) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,21) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,22) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,23) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,24) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,25) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,26) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,27) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,28) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,29) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,30) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(trap,31) __attribute__((weak,alias("irqhandler_killed_0")));

IRQHANDLER_DECL(ctrap,0) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,1) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,2) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,3) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,4) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,5) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,6) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,7) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,8) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,9) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,10) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,11) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,12) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,13) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,14) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,15) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,16) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,17) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,18) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,19) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,20) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,21) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,22) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,23) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,24) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,25) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,26) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,27) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,28) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,29) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,30) __attribute__((weak,alias("irqhandler_killed_0")));
IRQHANDLER_DECL(ctrap,31) __attribute__((weak,alias("irqhandler_killed_0")));
