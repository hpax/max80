#ifndef IO_H
#define IO_H

#include <stdint.h>
#include <stdarg.h>
#include <stdbool.h>
#include "myriscv/myriscv.h"
#include "ioregs.h"
#include "irq.h"

static __always_inline void relax(void)
{
    /* Placeholder for anything that might want to be done while waiting */
}

static __always_inline void set_leds(unsigned int leds)
{
    SYS_LED = leds;
}

static __always_inline void set_led(unsigned int led, bool on)
{
    uint8_t ledval = 0x70;	/* Preserve all */
    ledval &= ~(0x10 << led);
    ledval |= on << led;
    SYS_LED = ledval;
}

enum leds {
    LED_SDCARD,
    LED_DISKIO,
    LED_ABCBUS
};

static __always_inline no_return reset(unsigned int type)
{
    disable_irqs();
    for (;;)
	SYS_RESET = type;
}

extern const uint32_t time_zero;

static __always_inline uint32_t rdtime(void)
{
    uint32_t t;

    asm volatile("rdtime %0" : "=r" (t));
    return t;
}

static __always_inline uint64_t rdtimeq(void)
{
    uint32_t l, h, h1, h0;
    unsigned int err;

    do {
	asm volatile("lr.w %3, (zero) ; "
		     "rdtimeh %0 ; "
		     "rdtime %1 ; "
		     "rdtimeh %2 ; "
		     "sc.w %3, %3, (zero)"
		     : "=r" (h1), "=r" (l), "=r" (h0), "=r" (err));
    } while (unlikely(err));

    h = ((int32_t)l < 0) ? h1 : h0;
    return ((uint64_t)h << 32) + l;
}

static __always_inline void cdelay(uint32_t cycles)
{
    if (!__builtin_constant_p(cycles) || cycles >= 4) {
	uint32_t start = rdtime();
	while (rdtime() - start < cycles)
	    relax();
    }
}
static __always_inline void udelay(uint32_t us)
{
    cdelay(us * (CPU_HZ / 1000000));
}
static __always_inline void mdelay(uint32_t ms)
{
    cdelay(ms * (CPU_HZ / 1000));
}

static inline void i2c_set_speed(unsigned int khz)
{
    I2C_DIVISOR = ((CPU_HZ/4000)-1)/khz;
}

static __always_inline void wait_romcopy_done(void)
{
    /* The startup IRQ chain masks itself after its final transfer. */
    while ((irqmask() & (1U << ROMCOPY_IRQ)) ||
	   !(ROMCOPY_STATUS & ROMCOPY_STATUS_DONE))
	relax();

    __riscv_fence_i();
}

/* Read a random 32-bit number */
static inline uint32_t rdrand(void)
{
    waitfor(RANDOM_IRQ);
    return RANDOM_DATA;
}

#endif /* IO_H */
