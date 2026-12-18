/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "gdbstub.h"
#include "regstbl.h"
#include <riscv.h>

#if GDBSTUB_CONTEXTS < 2 || GDBSTUB_CONTEXTS > 32
#error GDBSTUB_CONTEXTS must be between 2 and 32
#endif

enum {
    packet_size		= (GDBSTUB_REGSIZE << 1) + 255,
    max_breakpoints	= 16
};

struct breakpoint {
    uint32_t address;
    uint8_t bytes[4];
    uint8_t size;
};

static unsigned int stopped_thread, general_thread;
static int continue_thread;
static struct breakpoint breakpoints[max_breakpoints];
static char input[packet_size + 1], output[packet_size + 1];
static int no_ack, awaiting_stop;
static const char hexdigits[] = "0123456789abcdef";

void gdbstub_init_state(void)
{
    no_ack = awaiting_stop = 0;
    memset(breakpoints, 0, sizeof(breakpoints));
}

static int digit(char c)
{
    unsigned char n = c - '0';
    if (n < 10)
        return n;
    n = (c | 0x20) - 'a';
    if (n < 6)
        return n + 10;
    return -1;
}

static inline int read_byte(unsigned char *c)
{
    int cc = gdbstub_read_byte();
    if (unlikely(cc < 0))
        return -1;
    *c = cc;
    return 0;
}

static inline int write_all(const void *data, size_t size)
{
    return gdbstub_write(data, size);
}

static int send_packet(const char *data, size_t length)
{
    unsigned char c, sum;
    do {
        sum = 0;
        if (write_all("$", 1))
            return -1;
        for (size_t i = 0; i < length; i++) {
            c = (unsigned char)data[i];
            if (c == '$' || c == '#' || c == '}' || c == '*') {
                unsigned char escaped[2] = { '}', (unsigned char)(c ^ 0x20) };
                sum += escaped[0] + escaped[1];
                if (write_all(escaped, 2))
                    return -1;
            } else {
                sum += c;
                if (write_all(&c, 1))
                    return -1;
            }
        }
        char end[3] = { '#', hexdigits[sum >> 4], hexdigits[sum & 15] };
        if (write_all(end, sizeof(end)))
            return -1;
        if (no_ack)
            return 0;
        if (read_byte(&c))
            return -1;
    } while (c == '-');
    return c == '+' ? 0 : -1;
}

static int receive_packet(void)
{
    unsigned char c, sum, a, b;
    size_t n;
    for (;;) {
        do {
            if (read_byte(&c))
                return -1;
        } while (c != '$');
        sum = 0;
        n = 0;
        int escaped = 0, overflow = 0;
        for (;;) {
            if (read_byte(&c))
                return -1;
            if (c == '#' && !escaped)
                break;
            sum += c;
            if (!escaped && c == '}') {
                escaped = 1;
                continue;
            }
            if (escaped) {
                c ^= 0x20;
                escaped = 0;
            }
            if (n < packet_size)
                input[n++] = (char)c;
            else
                overflow = 1;
        }
        if (read_byte(&a) || read_byte(&b))
            return -1;
        int hi = digit((char)a), lo = digit((char)b);
        int valid = hi >= 0 && lo >= 0 && sum == (unsigned)(hi * 16 + lo) &&
            !overflow && !escaped;
        if (!no_ack && write_all(valid ? "+" : "-", 1))
            return -1;
        if (valid) {
            input[n] = 0;
            return (int)n;
        }
    }
}

static int equal(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static int prefix(const char *s, const char *p)
{
    while (*p && *s == *p)
        s++, p++;
    return !*p;
}

static size_t length(const char *s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

static int parse_hex(const char **s, uint32_t *value)
{
    uint32_t v = 0;
    unsigned int n = 0;
    int d;
    while ((d = digit(**s)) >= 0) {
        if (++n > 8)
            return -1;
        v = (v << 4) | (unsigned)d;
        (*s)++;
    }
    if (!n)
        return -1;
    *value = v;
    return 0;
}

int gdbstub_parse_word(const char *s, uint32_t *v)
{
    uint32_t value = 0;
    for (unsigned int i = 0; i < 4; i++) {
        int a = digit(s[2 * i]), b = digit(s[2 * i + 1]);
        if (a < 0 || b < 0)
            return -1;
        value |= (uint32_t) (a * 16 + b) << (8 * i);
    }
    *v = value;
    return 0;
}

char *gdbstub_hexword(char *s, uint32_t value)
{
    for (unsigned int i = 0; i < 4; i++) {
        unsigned int b = (value >> (8 * i)) & 255;
        s[2 * i] = hexdigits[b >> 4];
        s[2 * i + 1] = hexdigits[b & 15];
    }
    return s + 8;
}

static char *put_hex(char *p, uint32_t value)
{
    unsigned int shift = 28;
    while (shift && !(value >> shift))
        shift -= 4;
    for (;;) {
        *p++ = hexdigits[(value >> shift) & 15];
        if (!shift)
            break;
        shift -= 4;
    }
    return p;
}

/* RSP reserves 0 for any thread and -1 for all threads. */
static int parse_thread(const char **p, int *thread)
{
    uint32_t id;
    if (prefix(*p, "-1")) {
        *p += 2;
        *thread = -1;
    } else {
        if (parse_hex(p, &id) || (id && !user_context_valid(id)))
            return -1;
        *thread = id;
    }
    return 0;
}

static const struct gdbstub_regs *find_register(unsigned int nr)
{
    for (size_t i = 0; i < GDBSTUB_NREGS; i++)
        if (gdbstub_regs[i].nr == nr)
            return &gdbstub_regs[i];
    return NULL;
}

static int memory_range(uint32_t address, uint32_t size)
{
    return !size || address <= UINT32_MAX - (size - 1);
}

static int overlaps_breakpoint(uint32_t address, uint32_t size)
{
    if (!size)
        return 0;
    for (unsigned int i = 0; i < max_breakpoints; i++)
        if (breakpoints[i].size &&
            address <= breakpoints[i].address + breakpoints[i].size - 1 &&
            breakpoints[i].address <= address + size - 1)
            return 1;
    return 0;
}

static int breakpoint_command(uint32_t address, uint32_t size, int insert)
{
    unsigned int i, free_slot = max_breakpoints;
    if ((size != 2 && size != 4) || (address & 1) ||
        !memory_range(address, size))
        return -1;
    for (i = 0; i < max_breakpoints; i++) {
        if (!breakpoints[i].size)
            free_slot = i;
        else if (breakpoints[i].address == address)
            break;
        else if (address <= breakpoints[i].address + breakpoints[i].size - 1 &&
                 breakpoints[i].address <= address + size - 1)
            return -1;
    }
    if (insert) {
        static const uint8_t trap2[] = { 0x02, 0x90 };
        static const uint8_t trap4[] = { 0x73, 0x00, 0x10, 0x00 };
        if (i != max_breakpoints)
            return breakpoints[i].size == size ? 0 : -1;
        if (free_slot == max_breakpoints)
            return -1;
        struct breakpoint *bp = &breakpoints[free_slot];
        if (gdbstub_read_memory(address, bp->bytes, size) ||
            gdbstub_write_memory(address, size == 2 ? trap2 : trap4, size))
            return -1;
        bp->address = address;
        bp->size = (uint8_t) size;
    } else {
        if (i == max_breakpoints || breakpoints[i].size != size)
            return -1;
        if (gdbstub_write_memory(address, breakpoints[i].bytes, size))
            return -1;
        breakpoints[i].size = 0;
    }
    gdbstub_sync_memory(address, size);
    return 0;
}

static int remove_breakpoints(void)
{
    for (unsigned int i = 0; i < max_breakpoints; i++) {
        if (breakpoints[i].size &&
            breakpoint_command(breakpoints[i].address, breakpoints[i].size, 0))
            return -1;
    }
    return 0;
}

static const char *thread_stop_reply(unsigned int cause, unsigned int thread)
{
    unsigned int signal;
    switch (cause) {
    case UINT32_MAX:
        signal = 0;
        break;
    case MCAUSE_BADINSN:
        signal = 4;
        break;
    case MCAUSE_BADPC:
    case MCAUSE_IBUSERR:
    case MCAUSE_LBUSERR:
    case MCAUSE_SBUSERR:
        signal = 11;
        break;
    default:
        signal = 5;
        break;
    }
    strcpy(output, "T00thread:");
    output[1] = hexdigits[signal >> 4];
    output[2] = hexdigits[signal & 15];
    char *p = put_hex(output + 10, thread);
    *p++ = ';';
    *p = 0;
    return output;
}

static const char *stop_reply(unsigned int cause)
{
    return thread_stop_reply(cause, stopped_thread);
}

static int resume(int step, int thread, const char *address)
{
    uint32_t pc;
    /* DCSR_STEP steps the interrupted hardware context, not a saved task. */
    if (step && thread > 0 && (unsigned int)thread != stopped_thread)
        return -1;
    if (*address) {
        if (parse_hex(&address, &pc) || *address || (pc & 1))
            return -1;
        if (gdbstub_set_register(REG_PC, thread > 0 ? (unsigned)thread :
                                stopped_thread, pc) < 0)
            return -1;
    }
    csrc(dcsr, DCSR_STEP);
    csrs(dcsr, step ? DCSR_STEP : 0);

    return 0;
}

__preserve_none int gdbstub_run(unsigned int cause, uint32_t dcsr)
{
    int result = -1;
    gdbstub_on_entry();
    stopped_thread = user_context();
    general_thread = stopped_thread;
    continue_thread = -1;

    if (!context_valid(dcsr_context(dcsr)) ||
        !user_context_valid(stopped_thread))
        goto out;

    gdbstub_init_regs();

    /* UART activity also raises HALTREQ during the initial handshake. */
    if (awaiting_stop) {
        const char *stop = stop_reply(cause);
        if (send_packet(stop, length(stop)))
            goto out;
        awaiting_stop = 0;
    }
    for (;;) {
        int n = receive_packet();
        if (n < 0)
            goto out;
        const char *p = input + 1;
        const char *reply = "";
        size_t reply_size = 0;
        uint32_t a, b;
        int action = 0, switch_no_ack = 0;
        output[0] = 0;

        switch (input[0]) {
        case '?':
            reply = stop_reply(cause);
            break;
        case 'g':
            if (*p) {
                reply = "E01";
                break;
            }
            reply_size = gdbstub_get_all_registers(output, general_thread);
            reply = reply_size ? output : "E01";
            break;
        case 'G':
            reply = gdbstub_set_all_registers(p, general_thread) ? "E01" : "OK";
            break;
        case 'p':
            if (parse_hex(&p, &a) || *p)
                reply = "E01";
            else {
                uint64_t value;
                int size = gdbstub_get_register(a, general_thread, &value);
                reply = "E01";
                if (size) {
                    gdbstub_hexword(output, value);
                    if (size == 8)
                        gdbstub_hexword(output + 8, value >> 32);
                    reply = output;
                    reply_size = size * 2;
                }
            }
            break;
        case 'P':
            {
                uint32_t rv;
                reply = "E01";
                if (parse_hex(&p, &a) || *p++ != '=')
                    break;
                const struct gdbstub_regs *reg = find_register(a);
                if (!reg || (reg->flags & (RF_RO | RF_64)) ||
                    length(p) != 8 || gdbstub_parse_word(p, &rv))
                    break;
                if (gdbstub_set_register(a, general_thread, rv) < 0)
                    break;
                reply = "OK";
                break;
            }
        case 'm':
            if (parse_hex(&p, &a) || *p++ != ',' || parse_hex(&p, &b) ||
                *p || b > packet_size / 2 || !memory_range(a, b))
                reply = "E01";
            else {
                uint8_t bytes[64];
                uint32_t done = 0;
                reply = output;
                while (done < b) {
                    size_t count =
                        b - done > sizeof(bytes) ? sizeof(bytes) : b - done;
                    if (gdbstub_read_memory(a + done, bytes, count)) {
                        reply = "E02";
                        break;
                    }
                    for (size_t j = 0; j < count; j++) {
                        output[2 * (done + j)] = hexdigits[bytes[j] >> 4];
                        output[2 * (done + j) + 1] = hexdigits[bytes[j] & 15];
                    }
                    done += count;
                }
                if (reply == output)
                    reply_size = b * 2u;
            }
            break;
        case 'M':
            if (parse_hex(&p, &a) || *p++ != ',' || parse_hex(&p, &b) ||
                *p++ != ':' || b > packet_size / 2 ||
                !memory_range(a, b) || length(p) != b * 2u)
                reply = "E01";
            else if (overlaps_breakpoint(a, b))
                reply = "E02";
            else {
                uint8_t bytes[64];
                uint32_t done = 0;
                reply = "OK";
                for (uint32_t i = 0; i < b * 2u; i++)
                    if (digit(p[i]) < 0) {
                        reply = "E01";
                        break;
                    }
                while (reply[0] == 'O' && done < b) {
                    size_t count =
                        b - done > sizeof(bytes) ? sizeof(bytes) : b - done;
                    for (size_t j = 0; j < count; j++)
                        bytes[j] =
                            (uint8_t) (digit(p[2 * (done + j)]) * 16 +
                                       digit(p[2 * (done + j) + 1]));
                    if (gdbstub_write_memory(a + done, bytes, count)) {
                        reply = "E02";
                        break;
                    }
                    done += count;
                }
                if (done)
                    gdbstub_sync_memory(a, done);
            }
            break;
        case 'Z':
        case 'z':
            if (*p++ != '0' || *p++ != ',' || parse_hex(&p, &a) ||
                *p++ != ',' || parse_hex(&p, &b) || *p)
                reply = "E01";
            else
                reply =
                    breakpoint_command(a, b, input[0] == 'Z') ? "E02" : "OK";
            break;
        case 'c':
        case 's':
            if (resume(input[0] == 's', continue_thread, p))
                reply = "E01";
            else {
                action = 1;
                awaiting_stop = 1;
            }
            break;
        case 'D':
            if (remove_breakpoints() || resume(0, -1, ""))
                reply = "E02";
            else {
                reply = "OK";
                action = 2;
            }
            break;
        case 'H':
            {
                char kind = *p++;
                int thread;
                if ((kind != 'c' && kind != 'g') ||
                    parse_thread(&p, &thread) || *p) {
                    reply = "E01";
                    break;
                }
                if (kind == 'g')
                    general_thread = thread > 0 ? (unsigned)thread : stopped_thread;
                else
                    continue_thread = thread;
                reply = "OK";
                break;
            }
        case 'T':
            if (parse_hex(&p, &a) || *p || !user_context_valid(a))
                reply = "E01";
            else
                reply = "OK";
            break;
        case 'q':
            if (prefix(p, "Supported")) {
                memcpy(output, "PacketSize=", 11);
                char *end = put_hex(output + 11, packet_size);
                strcpy(end, ";qXfer:features:read+;QStartNoAckMode+;swbreak+");
                reply = output;
            } else if (prefix(p, "Xfer:features:read:target.xml:")) {
                p += length("Xfer:features:read:target.xml:");
                if (parse_hex(&p, &a) || *p++ != ',' || parse_hex(&p, &b)
                    || *p)
                    reply = "E01";
                else {
                    reply = output;
                    size_t count = a < GDBSTUB_XMLSIZE ? GDBSTUB_XMLSIZE - a : 0;
                    if (count > b)
                        count = b;
                    if (count > packet_size - 1)
                        count = packet_size - 1;
                    output[0] = a < GDBSTUB_XMLSIZE &&
                        count < GDBSTUB_XMLSIZE - a ? 'm' : 'l';
                    if (count)
                        memcpy(output + 1, gdbstub_xmlreg + a, count);
                    reply_size = count + 1;
                }
            } else if (equal(p, "C")) {
                memcpy(output, "QC", 2);
                *put_hex(output + 2, general_thread) = 0;
                reply = output;
            } else if (equal(p, "fThreadInfo")) {
                char *end = output;
                *end++ = 'm';
                for (unsigned int i = 0; i < GDBSTUB_CONTEXTS; i++) {
                    if (!user_context_valid(i))
                        continue;
                    if (end != output + 1)
                        *end++ = ',';
                    end = put_hex(end, i);
                }
                *end = 0;
                reply = output;
            } else if (equal(p, "sThreadInfo"))
                reply = "l";
            else if (equal(p, "Attached"))
                reply = "1";
            else if (equal(p, "Offsets"))
                reply = "Text=0;Data=0;Bss=0";
            else if (equal(p, "Symbol::"))
                reply = "OK";
            else if (equal(p, "HostInfo") || equal(p, "ProcessInfo"))
                reply =
                    "triple:726973637633322d756e6b6e6f776e2d6e6f6e652d656c66;endian:little;ptrsize:4;";
            else if (prefix(p, "ThreadStopInfo")) {
                p += length("ThreadStopInfo");
                if (parse_hex(&p, &a) || *p || !user_context_valid(a))
                    reply = "E01";
                else
                    reply = thread_stop_reply(a == stopped_thread ? cause :
                                              UINT32_MAX, a);
            }
            break;
        case 'Q':
            if (equal(p, "StartNoAckMode")) {
                reply = "OK";
                switch_no_ack = 1;
            } else if (equal(p, "NonStop:0")) {
                reply = "OK";
            }
            break;
        case 'v':
            if (equal(p, "Cont?"))
                reply = "vCont;c;s";
            else if (prefix(p, "Cont;")) {
                p += 5;
                int thread = 0, step = 0, default_seen = 0, invalid = 0;
                uint32_t seen = 0;
                do {
                    if (!*p) {
                        invalid = 1;
                        break;
                    }
                    char op = *p++;
                    int id = -1;
                    if (*p == ':') {
                        p++;
                        if (parse_thread(&p, &id))
                            invalid = 1;
                    }
                    if (id > 0) {
                        if (seen & (1U << id))
                            invalid = 1;
                        seen |= 1U << id;
                    } else {
                        if (default_seen)
                            invalid = 1;
                        default_seen = 1;
                    }
                    if (op == 's' && !step) {
                        step = 1;
                        thread = id;
                    } else if (op != 'c') {
                        invalid = 1;
                    }
                    if (*p != ';')
                        break;
                    p++;
                } while (1);
                if (invalid || *p || resume(step, thread, "")) {
                    reply = "E01";
                } else {
                    action = 1;
                    awaiting_stop = 1;
                }
            }
            break;
        default:
            break;
        }
        if (action != 1) {
            if (!reply_size)
                reply_size = length(reply);
            if (send_packet(reply, reply_size))
                goto out;
        }
        if (switch_no_ack)
            no_ack = 1;
        if (action) {
            if (action == 2) {
                no_ack = 0;
                awaiting_stop = 0;
            }
            result = 0;
            break;
        }
    }
 out:
    gdbstub_flush_regs();
    if (result) {
        no_ack = 0;
        awaiting_stop = 0;
    }
    gdbstub_on_exit();
    return result;
}
