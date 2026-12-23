/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <riscv.h>
#undef noreturn
#include "test.h"
#undef CTX_DEBUG
#include "gdb/gdbstub.h"
#include "gdb/gdbstub_arch.h"
#include "gdb/regstbl.h"
#include "thread.h"

#define TEST_STACK_SIZE 640
static char test_stacks[GDBSTUB_CONTEXTS][TEST_STACK_SIZE] __aligned(16);
#define TEST_STACK(n) \
    { test_stacks[GDBSTUB_CONTEXTS - 1 - (n)] + TEST_STACK_SIZE, \
      (struct thread_tcb *)test_stacks[GDBSTUB_CONTEXTS - 1 - (n)] + 1 }
const struct thread_stack ___thread_stacks[GDBSTUB_CONTEXTS] = {
    TEST_STACK(0), TEST_STACK(1), TEST_STACK(2), TEST_STACK(3),
    TEST_STACK(4), TEST_STACK(5), TEST_STACK(6), TEST_STACK(7)
};
#undef TEST_STACK
static char rx[32768], expected[32768];
static size_t rx_len, rx_pos, expected_len, expected_pos;
static bool ack;
static char bulk[GDBSTUB_REGSIZE * 2 + 2];
static const char digits[] = "0123456789abcdef";

static void print_hex(uint32_t value)
{
    for (int shift = 28; shift >= 0; shift -= 4)
	tty_putc(digits[(value >> shift) & 15]);
}

static void check_at(bool ok, unsigned int line)
{
    if (!ok) {
	tty_puts("gdbstub regression failed at ");
	for (int shift = 12; shift >= 0; shift -= 4)
	    tty_putc(digits[(line >> shift) & 15]);
	tty_putc('\n');
	stop(TEST_FAIL);
    }
}
#define check(ok) check_at(!!(ok), __LINE__)

static void append(char *buf, size_t *len, char c)
{
    check(*len < sizeof rx);
    buf[(*len)++] = c;
}

static void frame(char *buf, size_t *len, const char *data)
{
    uint8_t sum = 0;
    bool wildcard = false;
    append(buf, len, '$');
    while (*data) {
	uint8_t c = *data++;
	wildcard |= c == '?';
	if (c == '$' || c == '#' || c == '}' || c == '*') {
	    append(buf, len, '}');
	    sum += '}';
	    c ^= 0x20;
	}
	append(buf, len, c);
	sum += c;
    }
    append(buf, len, '#');
    append(buf, len, wildcard && buf == expected ? '?' : digits[sum >> 4]);
    append(buf, len, wildcard && buf == expected ? '?' : digits[sum & 15]);
}

static void command(const char *request, const char *reply)
{
    frame(rx, &rx_len, request);
    if (ack)
	append(expected, &expected_len, '+');
    frame(expected, &expected_len, reply);
    if (ack)
	append(rx, &rx_len, '+');
}

void gdbstub_config_io(void) {}

int gdbstub_read_byte(void)
{
    return rx_pos < rx_len ? (uint8_t)rx[rx_pos++] : -1;
}

int gdbstub_write(const void *data, size_t size)
{
    const char *p = data;
    while (size--) {
	check(expected_pos < expected_len);
	char c = *p++, want = expected[expected_pos++];
	bool match = c == want || (want == '?' &&
				  ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')));
	if (!match) {
	    tty_puts("reply byte ");
	    print_hex(expected_pos - 1);
	    tty_puts(" expected/actual ");
	    tty_putc(want);
	    tty_putc('/');
	    tty_putc(c);
	    tty_putc('\n');
	}
	check(match);
    }
    return 0;
}

static void begin(const char *stop, bool continued)
{
    rx_len = rx_pos = expected_len = expected_pos = 0;
    ack = !continued;
    csrw(pa.user_context, MAIN_THREAD);
    csrw(dcsr, MAIN_THREAD << 21);
    csrw(dpc, 0x1000);
    if (stop) {
	frame(expected, &expected_len, stop);
	if (ack)
	    append(rx, &rx_len, '+');
    }
    if (ack) {
	append(rx, &rx_len, '+');
	command("QStartNoAckMode", "OK");
	ack = false;
    }
}

static void run(unsigned int cause)
{
    check(gdbstub_run(cause, get_dcsr()) == 0);
    check(rx_pos == rx_len && expected_pos == expected_len);
}

void __hot __start(void)
{
    memset(__dram_bss_start, 0, __dram_bss_end - __dram_bss_start);
    csrw(mstatus, 0);
    csrw(mie, 0);
    csrw(mscratch, 0);
    csrw(mepc, 0x4444);
    csrw(mcause, 0);
    csrw(pa.cie, 0);
    uint32_t registers[32];
    for (unsigned int i = 0; i < 32; i++)
	registers[i] = 0x12340000 + i;
    debug_wrregs(registers, 2);
    for (unsigned int i = 0; i < 32; i++)
	registers[i] = 0x76540000 + i;
    debug_wrregs(registers, MAX_THREAD);
    thread_tcb(2)->mepc = 0x2001;
    thread_tcb(MAX_THREAD)->mepc = 0x7001;

    begin(NULL, false);
    command("?", "T05thread:4;");
    command("D", "OK");
    run(MCAUSE_HALTREQ);
    tty_puts("gdbstub connection handshake passed\n");

    begin(NULL, false);
    command("qSupported", "PacketSize=3cf;qXfer:features:read+;QStartNoAckMode+;swbreak+");
    command("qfThreadInfo", "m2,3,4,5,6,7");
    command("qsThreadInfo", "l");
    command("qC", "QC4");
    command("?", "T05thread:4;");
    command("T0", "E01");
    command("T1", "E01");
    command("T2", "OK");
    command("T7", "OK");
    command("T8", "E01");
    command("Hg1", "E01");
    command("Hg8", "E01");
    command("Hg2junk", "E01");
    command("Hg2", "OK");
    command("p1", "01003412");
    command("p40", "00200000");
    command("Pe01=78563412", "OK");
    command("p1", "78563412");
    command("p123", "E01");
    command("P1=1234", "E01");
    command("P1=0011223z", "E01");
    command("P1=0011223344556677", "E01");
    command("P0=00000000", "E01");
    command("qC", "QC2");
    command("Hg7", "OK");
    command("p1", "01005476");
    command("p40", "00700000");
    command("P1=efcdab89", "OK");
    command("Hg2", "OK");
    command("p1", "78563412");
    command("Hg0", "OK");
    command("p40", "00100000");
    command("qRegisterInfo0", "");
    command("QNonStop:0", "OK");
    command("QNonStop:1", "");
    command("qThreadStopInfo4", "T05thread:4;");
    command("qThreadStopInfo7", "T00thread:7;");
    command("qThreadStopInfo1", "E01");
    command("m0,0", "");
    command("pf01", "????????????????");

    char query[80], xml[402];
    for (unsigned int offset = 0; offset < GDBSTUB_XMLSIZE; offset += 400) {
	char *p = strcpy(query, "qXfer:features:read:target.xml:");
	p += strlen(p);
	for (int shift = 28; shift >= 0; shift -= 4)
	    *p++ = digits[(offset >> shift) & 15];
	strcpy(p, ",190");
	size_t count = GDBSTUB_XMLSIZE - offset;
	if (count > 400)
	    count = 400;
	xml[0] = offset + count < GDBSTUB_XMLSIZE ? 'm' : 'l';
	memcpy(xml + 1, gdbstub_xmlreg + offset, count);
	xml[count + 1] = 0;
	command(query, xml);
    }
    command("qXfer:features:read:target.xml:ffffffff,100", "l");
    command("qXfer:features:read:target.xml:0,0", "m");
    command("Hc7", "OK");
    command("s", "E01");
    command("vCont;s:7;c", "E01");
    command("vCont;s:1", "E01");
    command("vCont;c;", "E01");
    command("vCont;s:4;s:2", "E01");
    command("Hc-1", "OK");
    frame(rx, &rx_len, "vCont;s:4;c");
    run(MCAUSE_HALTREQ);
    tty_puts("gdbstub thread protocol passed\n");
    check(!!(get_dcsr() & DCSR_STEP));
    debug_rdregs(registers, 2);
    check(registers[1] == 0x12345678);
    debug_rdregs(registers, MAX_THREAD);
    check(registers[1] == 0x89abcdef);

    begin("T05thread:4;", true);
    command("Hg7", "OK");
    gdbstub_init_regs();
    check(gdbstub_get_all_registers(bulk + 1, MAX_THREAD) == GDBSTUB_REGSIZE * 2);
    bulk[0] = 'G';
    gdbstub_hexword(bulk + 1 + gdbstub_regs[RIX_PC].offset * 2, 0x7010);
    bulk[GDBSTUB_REGSIZE * 2 + 1] = 0;
    command(bulk, "OK");
    gdbstub_hexword(bulk + 1 + gdbstub_regs[RIX_UPC].offset * 2, 0x7010);
    gdbstub_hexword(bulk + 1 + gdbstub_regs[RIX_DPC].offset * 2, 0x7010);
    for (size_t i = 0; i < GDBSTUB_NREGS; i++)
	if (gdbstub_regs[i].flags & RF_64)
	    memset(bulk + 1 + gdbstub_regs[i].offset * 2, '?', 16);
    command("g", bulk + 1);
    command("p40", "10700000");
    command("p17b1", "10700000");
    command("G00", "E01");
    command("qC", "QC7");
    command("D", "OK");
    run(MCAUSE_STEP);
    tty_puts("gdbstub bulk registers passed\n");
    check(user_context() == MAIN_THREAD);
    check(!(get_dcsr() & DCSR_STEP));
    check(thread_tcb(MAX_THREAD)->mepc == 0x7010);

    begin(NULL, false);
    csrw(dcsr, 0);
    csrw(mepc, 0x4445);
    command("?", "T04thread:4;");
    command("p40", "00100000");
    command("pe40", "44440000");
    command("p1ff4", "00000000");
    command("Pe40=88880000", "OK");
    command("pe40", "88880000");
    command("Hg7", "OK");
    command("p1ff4", "07000000");
    command("D", "OK");
    run(MCAUSE_BADINSN);
    check(csrr(mepc) == 0x8888);

    begin(NULL, false);
    command("?", "T0bthread:4;");
    command("Hc4", "OK");
    frame(rx, &rx_len, "c1004");
    run(MCAUSE_BADPC);
    check(csrr(dpc) == 0x1004);

    begin("T05thread:4;", true);
    command("D", "OK");
    run(MCAUSE_HALTREQ);

    begin(NULL, false);
    frame(rx, &rx_len, "c");
    run(MCAUSE_HALTREQ);

    /* A reset must discard protocol state left by an earlier debugger. */
    gdbstub_init_state();
    begin(NULL, false);
    command("?", "T05thread:4;");
    command("D", "OK");
    run(MCAUSE_HALTREQ);
    tty_puts("gdbstub reset handshake passed\n");
    stop(TEST_PASS);
}
