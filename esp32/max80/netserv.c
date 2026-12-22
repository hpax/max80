/* Copyright (C) 2026 H. Peter Anvin <hpa@zytor.com> */
#include "common.h"
#include "config.h"
#include "fpga.h"
#include "netserv.h"

#include <errno.h>
#include <fcntl.h>
#include <esp_timer.h>
#include <lwip/netdb.h>
#include <lwip/sockets.h>
#include <lwip/tcp.h>

#define NETSERV_TIMEOUT_MS 5000
#define NETSERV_CHUNK 1024

struct netserv_config {
    char host[256];
    unsigned long port, retry;
    unsigned int revision;
    bool enabled;
};

struct netserv {
    int fd;
    struct addrinfo *addresses, *next;
    unsigned int revision, generation;
    uint32_t session;
    uint32_t request;
    uint64_t retry_at, deadline;
    bool ready, connected, unavailable;
    const char *failure;
    int error;
    uint8_t rx[NETSERV_CHUNK], tx[NETSERV_CHUNK];
    size_t rx_len, rx_pos, tx_len, tx_pos;
};

static SemaphoreHandle_t config_lock;
static struct netserv_config config;

void netserv_config_update(void)
{
    if (!config_lock)
	config_lock = null_check(xSemaphoreCreateMutex());
    struct netserv_config cfg = {
	.port = getvar_uint(config_abc_netserv_port),
	.retry = getvar_uint(config_abc_netserv_retry),
	.enabled = getvar_bool(config_abc_netdev_enable)
    };
    const char *host = notempty(getvar_str(config_abc_netserv_host));
    if (strlen(host) < sizeof cfg.host)
	strcpy(cfg.host, host);
    xSemaphoreTake(config_lock, portMAX_DELAY);
    cfg.revision = config.revision;
    if (cfg.enabled != config.enabled || cfg.port != config.port ||
	strcmp(cfg.host, config.host)) {
	if (!++cfg.revision)
	    cfg.revision++;
    }
    config = cfg;
    xSemaphoreGive(config_lock);
}

static void netserv_close(struct netserv *net)
{
    if (net->session)
	esplink_netdev_connect(net->generation, net->session, false);
    if (net->fd >= 0)
	close(net->fd);
    if (net->addresses)
	freeaddrinfo(net->addresses);
    net->addresses = net->next = NULL;
    net->fd = -1;
    net->session = 0;
    net->ready = net->connected = false;
    net->unavailable = false;
    net->rx_pos = net->rx_len = net->tx_pos = net->tx_len = 0;
    net->failure = NULL;
    net->error = 0;
}

static void netserv_failure(struct netserv *net, const char *reason, int error)
{
    net->failure = reason;
    net->error = error;
}

static void netserv_log_close(const struct netserv *net, const char *reason,
			     int error)
{
    printf("[NET] Closing: %s; error=%d fd=%d connected=%u "
	   "generation=%u/%u session=%lu request=%lu revision=%u "
	   "rx_pending=%u tx_pending=%u\n",
	   reason, error, net->fd, (unsigned int)net->connected,
	   net->generation, esplink_generation(), (unsigned long)net->session,
	   (unsigned long)net->request, net->revision,
	   (unsigned int)(net->rx_len - net->rx_pos),
	   (unsigned int)(net->tx_len - net->tx_pos));
}

static void netserv_retry(struct netserv *net, const struct netserv_config *cfg,
			  uint64_t now, const char *reason, int error)
{
    netserv_log_close(net, reason, error);
    netserv_close(net);
    now = Max(now, (uint64_t)esp_timer_get_time() / 1000);
    net->retry_at = now + (uint64_t)cfg->retry * 1000;
    printf("[NET] Retry in %lu seconds\n", cfg->retry);
}

static bool socket_again(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}

static bool netserv_next_address(struct netserv *net, uint64_t now)
{
    while (net->next) {
	struct addrinfo *addr = net->next;
	net->next = addr->ai_next;
	net->fd = socket(addr->ai_family, addr->ai_socktype, addr->ai_protocol);
	if (net->fd < 0) {
	    netserv_failure(net, "socket", errno);
	    printf("[NET] socket failed: family=%d error=%d\n",
		   addr->ai_family, net->error);
	    continue;
	}
	printf("[NET] Connecting: fd=%d family=%d generation=%u session=%lu\n",
	       net->fd, addr->ai_family, net->generation,
	       (unsigned long)net->session);
	if (net->fd < FD_SETSIZE && !fcntl(net->fd, F_SETFL, O_NONBLOCK)) {
	    int one = 1;
	    setsockopt(net->fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
	    if (!connect(net->fd, addr->ai_addr, addr->ai_addrlen) ||
		errno == EINPROGRESS) {
		net->deadline = now + NETSERV_TIMEOUT_MS;
		return true;
	    }
	    netserv_failure(net, "connect", errno);
	} else {
	    netserv_failure(net, "fcntl/FD_SETSIZE",
			    net->fd >= FD_SETSIZE ? EMFILE : errno);
	}
	printf("[NET] Connection attempt failed: %s error=%d fd=%d\n",
	       net->failure, net->error, net->fd);
	close(net->fd);
	net->fd = -1;
    }
    return false;
}

static int netserv_connect_status(struct netserv *net)
{
    fd_set write, error;
    FD_ZERO(&write);
    FD_ZERO(&error);
    FD_SET(net->fd, &write);
    FD_SET(net->fd, &error);
    struct timeval timeout = {0};
    int rc = select(net->fd + 1, NULL, &write, &error, &timeout);
    if (rc < 0) {
	if (errno == EINTR)
	    return 0;
	netserv_failure(net, "connect select", errno);
	return -1;
    }
    if (!rc)
	return 0;
    int err = 0;
    socklen_t len = sizeof err;
    if (getsockopt(net->fd, SOL_SOCKET, SO_ERROR, &err, &len)) {
	netserv_failure(net, "connect getsockopt", errno);
	return -1;
    }
    if (err) {
	netserv_failure(net, "connect SO_ERROR", err);
	return -1;
    }
    return 1;
}

static bool netserv_transfer(struct netserv *net)
{
    if (net->ready && net->rx_pos < net->rx_len) {
	net->rx_pos += esplink_netdev_write(net->generation, net->session,
					   net->rx + net->rx_pos,
					   net->rx_len - net->rx_pos);
	if (net->rx_pos == net->rx_len)
	    net->rx_pos = net->rx_len = 0;
    }
    if (net->ready && net->tx_pos == net->tx_len) {
	net->tx_pos = 0;
	net->tx_len = esplink_netdev_read(net->generation, net->session,
					 net->tx, sizeof net->tx);
    }
    fd_set read, write;
    FD_ZERO(&read);
    FD_ZERO(&write);
    if (!net->rx_len)
	FD_SET(net->fd, &read);
    if (net->tx_pos < net->tx_len)
	FD_SET(net->fd, &write);
    struct timeval timeout = {0};
    int rc = select(net->fd + 1, &read, &write, NULL, &timeout);
    if (rc < 0) {
	if (errno == EINTR)
	    return true;
	netserv_failure(net, "transfer select", errno);
	return false;
    }
    if (FD_ISSET(net->fd, &write)) {
	ssize_t len = send(net->fd, net->tx + net->tx_pos,
			   net->tx_len - net->tx_pos, MSG_NOSIGNAL);
	if (len > 0)
	    net->tx_pos += len;
	else if (!len || !socket_again()) {
	    netserv_failure(net, len ? "send" : "send returned zero",
			    len ? errno : 0);
	    return false;
	}
    }
    if (FD_ISSET(net->fd, &read)) {
	ssize_t len = recv(net->fd, net->rx, sizeof net->rx, 0);
	if (len > 0)
	    net->rx_len = len;
	else if (!len || !socket_again()) {
	    netserv_failure(net, len ? "recv" : "peer EOF", len ? errno : 0);
	    return false;
	}
    }
    return true;
}

static void netserv_step(struct netserv *net, const struct netserv_config *cfg,
			 uint64_t now)
{
    unsigned int generation = esplink_generation();
    bool configured = cfg->enabled && cfg->host[0] &&
	cfg->port && cfg->port <= 65535;
    if (!configured && !net->unavailable) {
	if (net->session || net->fd >= 0) {
	    const char *reason = !cfg->enabled ? "device disabled" :
		"invalid host/port configuration";
	    netserv_log_close(net, reason, 0);
	    netserv_close(net);
	}
	net->retry_at = 0;
    }
    if (cfg->revision != net->revision) {
	if (net->session || net->fd >= 0) {
	    printf("[NET] State changed: generation=%u->%u revision=%u->%u\n",
		   net->generation, generation, net->revision, cfg->revision);
	    netserv_log_close(net, "configuration changed", 0);
	}
	netserv_close(net);
	net->revision = cfg->revision;
	net->generation = generation;
	net->retry_at = 0;
    }
    if (generation != net->generation) {
	printf("[NET] FPGA link %s: generation=%u->%u; preserving fd=%d\n",
	       generation ? "online" : "offline", net->generation,
	       generation, net->fd);
	net->generation = generation;
	net->session = 0;
	net->ready = false;
	net->unavailable = false;
    }
    uint32_t request;
    if (generation && esplink_netdev_request(generation, &request) &&
	request != net->request) {
	if (!request) {
	    /* A rebooted FPGA has not requested a new ABC session yet. */
	    net->request = 0;
	    net->session = 0;
	    net->ready = false;
	    goto transfer;
	}
	netserv_log_close(net, request & 1 ? "ABC session start (C2/data)" :
			  "ABC session close (C3)", 0);
	netserv_close(net);
	net->request = request;
	net->retry_at = 0;
    }
    if (!(net->request & 1))
	goto transfer;
    if (!generation)
	goto transfer;
    if (!net->session) {
	if (now < net->retry_at)
	    return;
	net->session = esplink_netdev_begin(generation, net->request,
					   net->connected);
	net->deadline = now + NETSERV_TIMEOUT_MS;
	if (!net->session)
	    goto transfer;
	printf("[NET] FPGA session started: generation=%u session=%lu\n",
	       generation, (unsigned long)net->session);
    }
    if (!configured) {
	if (!net->unavailable)
	    net->unavailable =
		esplink_netdev_connect(generation, net->session, false);
	net->retry_at = 0;
	return;
    }
    if (!net->ready) {
	net->ready = esplink_netdev_ready(generation, net->session);
	if (!net->ready) {
	    if (now >= net->deadline) {
		printf("[NET] FPGA acknowledgement timeout: generation=%u "
		       "session=%lu; preserving fd=%d\n", generation,
		       (unsigned long)net->session, net->fd);
		net->deadline = now + NETSERV_TIMEOUT_MS;
	    }
	    goto transfer;
	}
	if (net->connected &&
	    !esplink_netdev_connect(generation, net->session, true)) {
	    net->ready = false;
	    goto transfer;
	}
    }
    if (net->fd < 0) {
	if (!net->addresses) {
	    if (!getvar_bool(status_net_sta_conn) &&
		!getvar_bool(status_net_eth_conn) &&
		!getvar_uint(status_net_ap_clients)) {
		netserv_retry(net, cfg, now, "network offline", ENETDOWN);
		return;
	    }
	    char port[6];
	    snprintf(port, sizeof port, "%lu", cfg->port);
	    struct addrinfo hints = {
		.ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM,
		.ai_protocol = IPPROTO_TCP
	    };
	    int error = getaddrinfo(cfg->host, port, &hints, &net->addresses);
	    if (error) {
		netserv_retry(net, cfg, now, "DNS getaddrinfo", error);
		return;
	    }
	    net->next = net->addresses;
	    /* Recheck configuration and FPGA state after blocking DNS. */
	    return;
	}
	if (!netserv_next_address(net, now)) {
	    netserv_retry(net, cfg, now,
			  net->failure ? net->failure : "no usable address",
			  net->error);
	    return;
	}
    }
    if (!net->connected) {
	int status = netserv_connect_status(net);
	if (status < 0 || (!status && now >= net->deadline)) {
	    if (!status)
		netserv_failure(net, "TCP connect timeout", ETIMEDOUT);
	    printf("[NET] Connection attempt failed: %s error=%d fd=%d\n",
		   net->failure, net->error, net->fd);
	    close(net->fd);
	    net->fd = -1;
	    if (!netserv_next_address(net, now))
		netserv_retry(net, cfg, now, net->failure, net->error);
	    return;
	}
	if (!status)
	    return;
	net->connected = esplink_netdev_connect(generation, net->session, true);
	if (!net->connected) {
	    printf("[NET] FPGA rejected connected state; preserving fd=%d\n",
		   net->fd);
	    net->ready = false;
	    return;
	}
	freeaddrinfo(net->addresses);
	net->addresses = net->next = NULL;
	printf("[NET] Connected to %s:%lu; fd=%d generation=%u session=%lu\n",
	       cfg->host, cfg->port, net->fd, generation,
	       (unsigned long)net->session);
    }
transfer:
    if (net->connected && !netserv_transfer(net))
	netserv_retry(net, cfg, now, net->failure, net->error);
}

static void netserv_task(void *arg __unused)
{
    struct netserv net = { .fd = -1 };
    for (;;) {
	struct netserv_config cfg;
	xSemaphoreTake(config_lock, portMAX_DELAY);
	cfg = config;
	xSemaphoreGive(config_lock);
	netserv_step(&net, &cfg, (uint64_t)esp_timer_get_time() / 1000);
	vTaskDelay(Max(pdMS_TO_TICKS(1), 1));
    }
}

void netserv_init(void)
{
    if (!config_lock)
	netserv_config_update();
    if (xTaskCreate(netserv_task, "netserv", 6144, NULL, 2, NULL) != pdPASS)
	printf("[NET] Unable to start TCP service\n");
}
