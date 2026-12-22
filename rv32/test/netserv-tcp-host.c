/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include "esplink.h"

#define __unused __attribute__((unused))
#define Min(a,b) ((a) < (b) ? (a) : (b))
#define Max(a,b) ((a) > (b) ? (a) : (b))
#define null_check(x) (x)
#define notempty(x) ((x) ? (x) : "")
#define portMAX_DELAY 0
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define config_abc_netdev_enable 1
#define config_abc_netserv_host 2
#define config_abc_netserv_port 3
#define config_abc_netserv_retry 4
#define status_net_sta_conn 5
#define status_net_eth_conn 6
#define status_net_ap_clients 7
typedef void *SemaphoreHandle_t;
static SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (void *)1; }
static void xSemaphoreTake(void *s __unused, unsigned int t __unused) {}
static void xSemaphoreGive(void *s __unused) {}
static int xTaskCreate(void (*f)(void *) __unused, const char *name __unused,
                       unsigned int size __unused, void *arg __unused,
                       unsigned int prio __unused, void *task __unused) { return pdPASS; }
static void vTaskDelay(unsigned int ticks __unused) {}
static uint64_t esp_timer_get_time(void) { return 0; }
static bool network_online = true;
static bool getvar_bool(unsigned int var)
{
    return var == config_abc_netdev_enable || network_online;
}
static const char *getvar_str(unsigned int var __unused) { return "localhost"; }
static unsigned long getvar_uint(unsigned int var)
{
    return var == 3 ? 4680 : var == status_net_ap_clients ? 0 : 5;
}
static unsigned int link_generation = 1, begins, connects, send_calls;
static uint32_t session;
static uint32_t abc_request;
static bool acknowledged, available, connecting;
static uint8_t to_socket[8192], from_socket[37];
static size_t to_len, to_pos, from_len;
static unsigned int esplink_generation(void) { return link_generation; }
static bool esplink_netdev_request(unsigned int gen, uint32_t *request)
{
    if (!gen || gen != link_generation)
        return false;
    *request = abc_request;
    return true;
}
static uint32_t esplink_netdev_begin(unsigned int gen, uint32_t request,
                                    bool resume __unused)
{
    assert(gen == link_generation);
    assert(request == abc_request);
    begins++;
    available = false;
    connecting = true;
    return ++session;
}
static bool esplink_netdev_ready(unsigned int gen, uint32_t seq)
{
    return gen == link_generation && seq == session && acknowledged;
}
static bool esplink_netdev_connect(unsigned int gen, uint32_t seq, bool online)
{
    if (gen != link_generation || seq != session || (online && !acknowledged))
        return false;
    available = online;
    connecting = false;
    connects += online;
    return true;
}
static size_t esplink_netdev_read(unsigned int gen, uint32_t seq,
                                 void *buf, size_t len)
{
    assert(gen == link_generation && seq == session && available);
    len = Min(len, to_len - to_pos);
    memcpy(buf, to_socket + to_pos, len);
    to_pos += len;
    return len;
}
static size_t esplink_netdev_write(unsigned int gen, uint32_t seq,
                                  const void *buf, size_t len)
{
    assert(gen == link_generation && seq == session && available);
    len = Min(len, sizeof from_socket - from_len);
    memcpy(from_socket + from_len, buf, len);
    from_len += len;
    return len;
}
static ssize_t partial_send(int fd, const void *data, size_t len, int flags)
{
    if (++send_calls % 9 == 0) {
        errno = send_calls % 18 ? EAGAIN : EINTR;
        return -1;
    }
    return send(fd, data, Min(len, 7), flags);
}
static int resolve(const char *host, const char *port, const struct addrinfo *hints,
                    struct addrinfo **addresses)
{
    if (!strcmp(host, "unresolvable.invalid"))
        return EAI_NONAME;
    return getaddrinfo(host, port, hints, addresses);
}
static char diagnostics[32768];
static size_t diagnostics_len;
static int injected_select_error;
static int diagnostic_printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int len = vsnprintf(diagnostics + diagnostics_len,
                        sizeof diagnostics - diagnostics_len, format, args);
    va_end(args);
    assert(len >= 0 && (size_t)len < sizeof diagnostics - diagnostics_len);
    diagnostics_len += len;
    return len;
}
static int diagnostic_select(int n, fd_set *read, fd_set *write,
                             fd_set *error, struct timeval *timeout)
{
    if (injected_select_error) {
        errno = injected_select_error;
        injected_select_error = 0;
        return -1;
    }
    return select(n, read, write, error, timeout);
}
static void clear_diagnostics(void)
{
    diagnostics_len = 0;
    diagnostics[0] = 0;
}
#define send partial_send
#define getaddrinfo resolve
#define printf diagnostic_printf
#define select diagnostic_select
/* IMPLEMENTATION */
#undef send
#undef getaddrinfo
#undef printf
#undef select

static int listener(unsigned long *port, bool listen_on)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    assert(fd >= 0);
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    assert(!bind(fd, (struct sockaddr *)&addr, sizeof addr));
    socklen_t len = sizeof addr;
    assert(!getsockname(fd, (struct sockaddr *)&addr, &len));
    *port = ntohs(addr.sin_port);
    assert(!fcntl(fd, F_SETFL, O_NONBLOCK));
    if (listen_on)
        assert(!listen(fd, 1));
    return fd;
}

static int connect_peer(struct netserv *net, const struct netserv_config *cfg,
                        int server, uint64_t now)
{
    int fd = -1;
    for (unsigned int i = 0; i < 1000 && (!net->connected || fd < 0); i++) {
        netserv_step(net, cfg, now + i);
        if (fd < 0)
            fd = accept(server, NULL, NULL);
    }
    assert(net->connected && available && fd >= 0);
    assert(!fcntl(fd, F_SETFL, O_NONBLOCK));
    return fd;
}

static int live_server(unsigned long port)
{
    struct netserv_config cfg = {
        .host = "127.0.0.1", .port = port, .retry = 5,
        .revision = 1, .enabled = true
    };
    struct netserv net = { .fd = -1 };
    acknowledged = true;
    abc_request = 3;
    for (unsigned int i = 0; i < 2000 && !net.connected; i++) {
        netserv_step(&net, &cfg, i);
        usleep(1000);
    }
    assert(net.connected);
    int saved_fd = net.fd;
    clear_diagnostics();
    link_generation = 0;
    for (unsigned int i = 0; i < 1000; i++) {
        netserv_step(&net, &cfg, 2000 + i);
        assert(net.connected && net.fd == saved_fd && !net.ready);
        usleep(1000);
    }
    link_generation = 2;
    for (unsigned int i = 0; i < 1000; i++) {
        netserv_step(&net, &cfg, 3000 + i);
        assert(net.connected && net.fd == saved_fd && net.ready);
        usleep(1000);
    }
    assert(!strstr(diagnostics, "Closing:"));
    abc_request = 4;
    netserv_step(&net, &cfg, 4000);
    assert(!net.connected && net.fd == -1);
    puts("PASS: live localhost server retains TCP through FPGA offline/recovery until explicit C3");
    return 0;
}

int main(void)
{
    const char *port = getenv("MAX80_NETSERV_TEST_PORT");
    if (port)
        return live_server(strtoul(port, NULL, 10));
    netserv_init();
    assert(config.enabled && !strcmp(config.host, "localhost"));
    struct netserv_config cfg = { .host = "localhost", .retry = 5, .revision = 1 };
    int server = listener(&cfg.port, true), remote = -1;
    struct netserv net = { .fd = -1 };
    netserv_step(&net, &cfg, 0);
    assert(!begins && net.fd == -1);
    cfg.enabled = true;
    link_generation = 0;
    netserv_step(&net, &cfg, 0);
    assert(!begins);
    link_generation = 1;
    netserv_step(&net, &cfg, 0);
    assert(!begins && net.fd == -1 && !available);
    abc_request = 3;
    netserv_step(&net, &cfg, 0);
    assert(begins == 1 && net.fd == -1 && !available && connecting);
    acknowledged = true;
    for (unsigned int i = 0; i < 1000 && (!net.connected || remote < 0); i++) {
        netserv_step(&net, &cfg, i);
        if (remote < 0)
            remote = accept(server, NULL, NULL);
    }
    assert(net.connected && available && remote >= 0);
    assert(!fcntl(remote, F_SETFL, O_NONBLOCK));
    int small = 1024;
    setsockopt(net.fd, SOL_SOCKET, SO_SNDBUF, &small, sizeof small);
    for (size_t i = 0; i < sizeof to_socket; i++)
        to_socket[i] = (uint8_t)i;
    to_len = sizeof to_socket;
    uint8_t response[4096], received[8192], delivered[4096];
    for (size_t i = 0; i < sizeof response; i++)
        response[i] = (uint8_t)(i * 7);
    size_t sent = 0, read_len = 0, delivered_len = 0;
    for (unsigned int i = 0; i < 30000 &&
         (read_len < sizeof received || delivered_len < sizeof delivered); i++) {
        if (sent < sizeof response) {
            ssize_t n = send(remote, response + sent, sizeof response - sent, MSG_NOSIGNAL);
            if (n > 0)
                sent += n;
        }
        netserv_step(&net, &cfg, i);
        assert(net.connected);
        ssize_t n = recv(remote, received + read_len, sizeof received - read_len, 0);
        if (n > 0)
            read_len += n;
        if (i == 100)
            assert(from_len == sizeof from_socket && net.rx_pos < net.rx_len);
        if (i > 100) {
            memcpy(delivered + delivered_len, from_socket, from_len);
            delivered_len += from_len;
            from_len = 0;
        }
    }
    assert(read_len == sizeof received && delivered_len == sizeof delivered);
    assert(!memcmp(received, to_socket, sizeof received));
    assert(!memcmp(delivered, response, sizeof delivered));
    puts("PASS: localhost TCP, address fallback, partial writes, EINTR/EAGAIN and bidirectional backpressure");
    clear_diagnostics();
    for (unsigned int i = 0; i < 4; i++)
        netserv_step(&net, &cfg, 86400000 + i);
    assert(net.connected && !diagnostics_len);
    puts("PASS: established idle connection has no inactivity timeout or diagnostic spam");
    close(remote);
    for (unsigned int i = 0; i < 1000 && net.connected; i++)
        netserv_step(&net, &cfg, 35000 + i);
    assert(!net.connected && !available && !connecting &&
           net.fd == -1 && net.retry_at >= 40000);
    assert(strstr(diagnostics, "Closing: peer EOF; error=0"));
    assert(strstr(diagnostics, "generation=1/1"));
    assert(strstr(diagnostics, "Retry in 5 seconds"));
    remote = connect_peer(&net, &cfg, server, net.retry_at);
    unsigned int old_begins = begins;
    strcpy(cfg.host, "127.0.0.1");
    cfg.revision++;
    close(remote);
    remote = connect_peer(&net, &cfg, server, 45000);
    assert(begins == old_begins + 1);
    assert(strstr(diagnostics, "Closing: configuration changed"));
    old_begins = begins;
    int saved_fd = net.fd;
    link_generation = 0;
    clear_diagnostics();
    netserv_step(&net, &cfg, 46000);
    assert(net.connected && net.fd == saved_fd && !net.ready && !net.session);
    assert(!strstr(diagnostics, "Closing:"));
    assert(send(remote, "pause", 5, MSG_NOSIGNAL) == 5);
    for (unsigned int i = 0; i < 1000 && !net.rx_len; i++)
        netserv_step(&net, &cfg, 46000 + i);
    assert(net.rx_len == 5 && net.rx_pos == 0);
    acknowledged = false;
    link_generation = 2;
    netserv_step(&net, &cfg, 46000);
    netserv_step(&net, &cfg, 52000);
    assert(net.connected && net.fd == saved_fd && !net.ready);
    assert(strstr(diagnostics, "FPGA acknowledgement timeout:"));
    assert(!strstr(diagnostics, "Closing:"));
    acknowledged = true;
    from_len = 0;
    for (unsigned int i = 0; i < 1000 && (!net.ready || net.rx_len); i++)
        netserv_step(&net, &cfg, 46000 + i);
    assert(net.connected && net.fd == saved_fd && net.ready &&
           net.generation == link_generation && begins == old_begins + 1);
    assert(from_len == 5 && !memcmp(from_socket, "pause", 5));
    assert(!strstr(diagnostics, "Closing:"));
    from_len = 0;
    puts("PASS: transient FPGA offline and generation change preserve TCP and pending receive data");
    abc_request += 2;
    old_begins = begins;
    close(remote);
    remote = connect_peer(&net, &cfg, server, 46500);
    assert(begins == old_begins + 1);
    assert(strstr(diagnostics, "ABC session start (C2/data)"));
    abc_request = (abc_request + 2) & ~1U;
    netserv_step(&net, &cfg, 46600);
    assert(net.fd == -1 && !net.connected);
    assert(strstr(diagnostics, "ABC session close (C3)"));
    close(remote);
    for (unsigned int i = 0; i < 5; i++)
        netserv_step(&net, &cfg, 46700 + i);
    assert(net.fd == -1 && begins == old_begins + 1);
    abc_request += 3;
    remote = connect_peer(&net, &cfg, server, 46800);
    puts("PASS: explicit session start reconnects, close stays closed until a new request");
    old_begins = begins;
    link_generation++;
    saved_fd = net.fd;
    netserv_step(&net, &cfg, 46900);
    assert(net.generation == link_generation && begins == old_begins + 1);
    assert(net.fd == saved_fd && net.connected);
    puts("PASS: peer EOF retry, host change and FPGA-generation reattachment");
    abc_request = 0;
    netserv_step(&net, &cfg, 46901);
    assert(net.fd == saved_fd && net.connected && !net.ready);
    old_begins = begins;
    abc_request = 3;
    close(remote);
    remote = connect_peer(&net, &cfg, server, 46902);
    assert(net.connected && begins == old_begins + 1);
    puts("PASS: a rebooted FPGA waits for a new ABC request without closing TCP prematurely");
    clear_diagnostics();
    from_len = sizeof from_socket;
    net.rx_pos = 0;
    net.rx_len = sizeof net.rx;
    injected_select_error = EINVAL;
    netserv_step(&net, &cfg, 47000);
    assert(!net.connected && net.fd == -1 && net.retry_at == 52000);
    char expected_error[32];
    snprintf(expected_error, sizeof expected_error, "error=%d", EINVAL);
    assert(strstr(diagnostics, "Closing: transfer select"));
    assert(strstr(diagnostics, expected_error));
    assert(strstr(diagnostics, "rx_pending=1024 tx_pending=0"));
    close(remote);
    from_len = 0;
    remote = connect_peer(&net, &cfg, server, net.retry_at);
    puts("PASS: socket error diagnostics retain the failing operation, errno and pending data");
    cfg.enabled = false;
    netserv_step(&net, &cfg, 47000);
    assert(net.fd == -1 && !available && !connecting && net.unavailable);
    assert(strstr(diagnostics, "Closing: device disabled"));
    close(remote);
    close(server);

    cfg.enabled = true;
    strcpy(cfg.host, "127.0.0.1");
    cfg.revision++;
    server = listener(&cfg.port, false);
    clear_diagnostics();
    for (unsigned int i = 0; i < 1000 && !net.retry_at; i++)
        netserv_step(&net, &cfg, 50000 + i);
    assert(net.retry_at >= 55000 && net.fd == -1 && !available && !connecting);
    snprintf(expected_error, sizeof expected_error, "error=%d", ECONNREFUSED);
    assert(strstr(diagnostics, "Connection attempt failed:"));
    assert(strstr(diagnostics, expected_error));
    unsigned int before = begins;
    netserv_step(&net, &cfg, net.retry_at - 1);
    assert(begins == before);
    netserv_step(&net, &cfg, net.retry_at);
    assert(begins == before + 1);
    close(server);
    netserv_close(&net);
    strcpy(cfg.host, "unresolvable.invalid");
    cfg.revision++;
    clear_diagnostics();
    netserv_step(&net, &cfg, 60000);
    assert(net.retry_at == 65000 && net.fd == -1 && !connecting);
    snprintf(expected_error, sizeof expected_error, "error=%d", EAI_NONAME);
    assert(strstr(diagnostics, "Closing: DNS getaddrinfo"));
    assert(strstr(diagnostics, expected_error));
    netserv_step(&net, &cfg, 64999);
    assert(net.fd == -1);
    cfg.port = 70000;
    netserv_step(&net, &cfg, 65000);
    assert(net.fd == -1 && !available && !connecting);
    before = begins;
    netserv_step(&net, &cfg, 65001);
    assert(begins == before && !available && !connecting);
    cfg.port = 4680;
    cfg.revision++;
    network_online = false;
    clear_diagnostics();
    netserv_step(&net, &cfg, 66000);
    assert(net.fd == -1 && !available && !connecting && net.retry_at == 71000);
    assert(strstr(diagnostics, "Closing: network offline"));
    puts("PASS: enable/FPGA/ack gating, failed connect/DNS retry cadence and invalid port rejection");
    return 0;
}
