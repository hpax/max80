/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <riscv.h>
#undef noreturn
#include "test.h"
#undef CTX_DEBUG
#include "common.h"
#include "sys.h"
#include "io.h"
#include "abcio.h"

static volatile uint16_t busy_status, busy_mask;
static volatile uint8_t out_addr, out_data, inp0, inp1;
static volatile uint32_t busy, inp;

/* Exercise the firmware handler with RAM-backed peripheral registers. */
#undef ABC_BUSY_STATUS
#undef ABC_BUSY_MASK
#undef ABC_OUT_ADDR
#undef ABC_OUT_DATA
#undef ABC_INP0_DATA
#undef ABC_INP1_DATA
#undef ABC_BUSY
#undef ABC_INP
#define ABC_BUSY_STATUS busy_status
#define ABC_BUSY_MASK busy_mask
#define ABC_OUT_ADDR out_addr
#define ABC_OUT_DATA out_data
#define ABC_INP0_DATA inp0
#define ABC_INP1_DATA inp1
#define ABC_BUSY busy
#define ABC_INP inp

#include "../abcio.c"

notifier_t abc_notifier;

__preserve_most void notifier_send(notifier_t *notifier, uint32_t events)
{
    if (notifier != &abc_notifier || events != ABCEVENT_BUSIO)
	stop(TEST_FAIL);
    notifier->events |= events;
}

static __sbss unsigned int calls[3];
static __sbss uint8_t expected_devsel;
static ABC_CALLBACK(on_reset);
static __dram_data struct abc_dev devices[3] = {
    { .callback_mask = 0x80, .callback_rst = on_reset },
    { .callback_mask = 0x104 },
    { .callback_mask = 0x80, .callback_rst = on_reset }
};

static ABC_CALLBACK(on_reset)
{
    if ((dev != &devices[0] && dev != &devices[2]) ||
	data != expected_devsel || addr != 7)
	stop(TEST_FAIL);
    calls[dev - devices]++;
}

void __hot __start(void)
{
    const uint32_t expected_mask = ABC_BUSY_BUSCHG | 0x82;
    abc_notifier = NOTIFIER_INIT;
    for (unsigned int i = 0; i < 65; i++)
	abc_device[i] = NULL;
    for (unsigned int i = 0; i < 3; i++)
	calls[i] = 0;
    abc_device[36] = &devices[0];
    abc_device[54] = &devices[1];
    abc_device[63] = &devices[2];
    abc_devsel = 54;
    _abc_selected_dev = &devices[1];
    busy_status = 0x80;
    out_addr = 7;
    out_data = 0;
    expected_devsel = 54;

    irqhandler_abc_0(ABC_IRQ, MAIN_THREAD);
    if (calls[0] != 1 || calls[1] || calls[2] != 1 ||
	abc_devsel != DEVSEL_NONE || _abc_selected_dev ||
	busy != ((expected_mask << 16) | 0x80) ||
	busy_mask != expected_mask || inp ||
	abc_notifier.events != ABCEVENT_BUSIO)
	stop(TEST_FAIL);

    expected_devsel = DEVSEL_NONE;
    abc_notifier.events = 0;
    irqhandler_abc_0(ABC_IRQ, MAIN_THREAD);
    if (calls[0] != 2 || calls[1] || calls[2] != 2 ||
	abc_notifier.events != ABCEVENT_BUSIO)
	stop(TEST_FAIL);
    stop(TEST_PASS);
}
