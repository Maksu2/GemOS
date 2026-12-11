#include "http.h"

#include "drivers/pit.h"
#include "drivers/rtl8139.h"
#include "drivers/serial.h"
#include "kernel/fs/gemfs.h"
#include "kernel/include/heap.h"
#include "kernel/scheduler.h"
#include "lwip/dhcp.h"
#include "lwip/etharp.h"
#include "lwip/init.h"
#include "lwip/tcp.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"
#include <gemos/syscall_abi.h>
#include <string.h>

enum {
  BODY_LIMIT = 64 * 1024, HEADER_LIMIT = 2048,
  DHCP_MS = 8000, HTTP_MS = 8000, POLL_MS = 10, RX_BUDGET = 8,
};

static struct netif nic;
static uint8_t frame[RTL8139_FRAME_MAX];
static int initialized, dhcp_started, busy;

struct download {
  struct tcp_pcb *pcb;
  char request[GEMOS_HTTP_URL_MAX + 80];
  uint8_t *payload;
  uint32_t used;
  int done, error;
};

u32_t sys_now(void) { return (u32_t)timer_get_ticks(); }

uint32_t gemos_lwip_random(void) {
  static uint32_t state = 0x71da6b29U;
  state ^= sys_now();
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  if (!state) state = 0x71da6b29U;
  return state;
}

void gemos_lwip_assert(const char *message) {
  serial_print("[NET] lwIP assertion: ");
  serial_print(message);
  serial_print("\n");
  for (;;) __asm__ volatile("cli; hlt");
}

static err_t ethernet_send(struct netif *netif, struct pbuf *p) {
  (void)netif;
  /* RX is already in a pbuf before lwIP can call the output hook. */
  if (p->tot_len > sizeof(frame)) return ERR_BUF;
  pbuf_copy_partial(p, frame, p->tot_len, 0);
  return rtl8139_send(frame, p->tot_len) ? ERR_OK : ERR_IF;
}

static err_t ethernet_open(struct netif *netif) {
  if (!rtl8139_open(netif->hwaddr)) return ERR_IF;
  netif->name[0] = 'r';
  netif->name[1] = 't';
  netif->hwaddr_len = 6;
  netif->mtu = 1500;
  netif->flags = NETIF_FLAG_ETHERNET | NETIF_FLAG_ETHARP | NETIF_FLAG_BROADCAST;
  netif->output = etharp_output;
  netif->linkoutput = ethernet_send;
  return ERR_OK;
}

static void service_network(void) {
  for (unsigned i = 0; i < RX_BUDGET; ++i) {
    uint16_t size = rtl8139_receive(frame);
    if (!size) break;
    struct pbuf *p = pbuf_alloc(PBUF_RAW, size, PBUF_POOL);
    if (!p) break;
    if (pbuf_take(p, frame, size) != ERR_OK || nic.input(p, &nic) != ERR_OK)
      pbuf_free(p);
  }
  sys_check_timeouts();
}

static void wait_poll(void) {
  scheduler_block_current(timer_get_ticks() + POLL_MS);
  scheduler_yield();
}

static int is_digit(char c) { return c >= '0' && c <= '9'; }

static int number(const char **text, unsigned max, unsigned *result) {
  const char *p = *text;
  unsigned n = 0;
  if (!is_digit(*p)) return 0;
  do {
    n = n * 10U + (unsigned)(*p++ - '0');
    if (n > max) return 0;
  } while (is_digit(*p));
  *text = p;
  *result = n;
  return 1;
}

static int build_request(struct download *d, const char *url,
                         ip_addr_t *host, uint16_t *port) {
  if (strlen(url) >= GEMOS_HTTP_URL_MAX || strncmp(url, "http://", 7)) return 0;
  const char *authority = url + 7;
  const char *p = authority;
  unsigned octet[4], port_number = 80;
  for (unsigned i = 0; i < 4; ++i) {
    if (!number(&p, 255, &octet[i])) return 0;
    if (i < 3 && *p++ != '.') return 0;
  }
  if (octet[0] == 0 || octet[0] == 127 || octet[0] >= 224) return 0;
  if (*p == ':') {
    ++p;
    if (!number(&p, 65535, &port_number) || !port_number) return 0;
  }
  if (*p && *p != '/') return 0;
  const char *path = *p ? p : "/";
  for (const unsigned char *c = (const unsigned char *)path; *c; ++c)
    if (*c < 33 || *c > 126 || *c == '#') return 0;
  IP_ADDR4(host, octet[0], octet[1], octet[2], octet[3]);
  *port = (uint16_t)port_number;
  strcpy(d->request, "GET ");
  strcat(d->request, path);
  strcat(d->request, " HTTP/1.0\r\nHost: ");
  size_t offset = strlen(d->request);
  memcpy(d->request + offset, authority, (size_t)(p - authority));
  d->request[offset + (size_t)(p - authority)] = '\0';
  strcat(d->request, "\r\nConnection: close\r\n\r\n");
  return 1;
}

static void tcp_failed(void *arg, err_t reason) {
  (void)reason;
  struct download *d = arg;
  d->pcb = NULL;
  d->error = GEMOS_ERR_IO;
  d->done = 1;
}

static void abort_download(struct download *d) {
  tcp_err(d->pcb, NULL);
  tcp_abort(d->pcb);
  d->pcb = NULL;
}

static err_t tcp_received(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t error) {
  struct download *d = arg;
  if (!p && error == ERR_OK) {
    tcp_arg(pcb, NULL);
    tcp_err(pcb, NULL);
    tcp_recv(pcb, NULL);
    if (tcp_close(pcb) != ERR_OK) {
      abort_download(d);
      d->done = 1;
      return ERR_ABRT;
    }
    d->pcb = NULL;
    d->done = 1;
    return ERR_OK;
  }
  if (error != ERR_OK || d->used + p->tot_len > BODY_LIMIT + HEADER_LIMIT) {
    if (p) pbuf_free(p);
    d->error = error == ERR_OK ? GEMOS_ERR_TOO_BIG : GEMOS_ERR_IO;
    d->done = 1;
    abort_download(d);
    return ERR_ABRT;
  }
  pbuf_copy_partial(p, d->payload + d->used, p->tot_len, 0);
  d->used += p->tot_len;
  tcp_recved(pcb, p->tot_len);
  pbuf_free(p);
  return ERR_OK;
}

static err_t tcp_connected(void *arg, struct tcp_pcb *pcb, err_t error) {
  struct download *d = arg;
  if (error == ERR_OK) {
    error = tcp_write(pcb, d->request, (u16_t)strlen(d->request), TCP_WRITE_FLAG_COPY);
    if (error == ERR_OK && tcp_output(pcb) == ERR_OK) return ERR_OK;
  }
  d->error = GEMOS_ERR_IO;
  d->done = 1;
  abort_download(d);
  return ERR_ABRT;
}

static const char *line_end(const char *p, const char *limit) {
  for (; limit - p >= 2; ++p)
    if (p[0] == '\r' && p[1] == '\n') return p;
  return NULL;
}

static int same_header(const char *p, const char *end, const char *name) {
  if ((size_t)(end - p) < strlen(name)) return 0;
  while (*name) {
    char c = *p++;
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (c != *name++) return 0;
  }
  return 1;
}

static int save_response(struct download *d, const char *path) {
  const char *begin = (const char *)d->payload;
  const char *limit = begin + (d->used < HEADER_LIMIT ? d->used : HEADER_LIMIT);
  const char *end = line_end(begin, limit);
  unsigned length = 0;
  int have_length = 0;
  if (!end || end - begin < 12 ||
      (strncmp(begin, "HTTP/1.0 200", 12) && strncmp(begin, "HTTP/1.1 200", 12)) ||
      (end - begin > 12 && begin[12] != ' ')) return GEMOS_ERR_FORMAT;
  const char *line = end + 2;
  while ((end = line_end(line, limit)) && end != line) {
    if (same_header(line, end, "transfer-encoding:") ||
        same_header(line, end, "content-encoding:")) return GEMOS_ERR_FORMAT;
    if (same_header(line, end, "content-length:")) {
      const char *value = line + 15;
      while (value < end && (*value == ' ' || *value == '\t')) ++value;
      if (have_length || value == end || !number(&value, BODY_LIMIT, &length))
        return GEMOS_ERR_FORMAT;
      while (value < end && (*value == ' ' || *value == '\t')) ++value;
      if (value != end) return GEMOS_ERR_FORMAT;
      have_length = 1;
    }
    line = end + 2;
  }
  if (!end || !have_length || d->used - (uint32_t)(end + 2 - begin) != length)
    return GEMOS_ERR_FORMAT;
  if (scheduler_kill_pending()) return GEMOS_ERR_CANCELLED;
  int written = gemfs_create_user(path, end + 2, length);
  if (written == GEMFS_ERR_EXIST) return GEMOS_ERR_EXIST;
  if (written == GEMFS_ERR_DENIED) return GEMOS_ERR_DENIED;
  return written < 0 ? GEMOS_ERR_IO : written;
}

static int download_file(struct download *d, const ip_addr_t *host, uint16_t port) {
  if (!initialized) {
    if (!rtl8139_open(nic.hwaddr)) return GEMOS_ERR_NET_ADAPTER;
    lwip_init();
    if (!netif_add(&nic, IP4_ADDR_ANY, IP4_ADDR_ANY, IP4_ADDR_ANY, NULL,
                   ethernet_open, ethernet_input)) return GEMOS_ERR_NET_ADAPTER;
    netif_set_default(&nic);
    netif_set_link_up(&nic);
    netif_set_up(&nic);
    initialized = 1;
  }
  if (!dhcp_started) {
    if (dhcp_start(&nic) != ERR_OK) return GEMOS_ERR_NET_DHCP;
    dhcp_started = 1;
  }
  uint64_t deadline = timer_get_ticks() + DHCP_MS;
  do {
    service_network();
    if (dhcp_supplied_address(&nic)) break;
    if (scheduler_kill_pending()) return GEMOS_ERR_CANCELLED;
    if (timer_get_ticks() >= deadline) return GEMOS_ERR_NET_DHCP;
    wait_poll();
  } while (1);

  d->pcb = tcp_new();
  if (!d->pcb) return GEMOS_ERR_NOMEM;
  tcp_arg(d->pcb, d);
  tcp_err(d->pcb, tcp_failed);
  tcp_recv(d->pcb, tcp_received);
  if (tcp_connect(d->pcb, host, port, tcp_connected) != ERR_OK)
    return GEMOS_ERR_IO;
  deadline = timer_get_ticks() + HTTP_MS;
  while (!d->done) {
    service_network();
    if (d->done) break;
    if (scheduler_kill_pending()) return GEMOS_ERR_CANCELLED;
    if (timer_get_ticks() >= deadline) return GEMOS_ERR_NET_TIMEOUT;
    wait_poll();
  }
  return d->error;
}

int net_http_get(const char *url, const char *path) {
  struct download d = {0};
  ip_addr_t host;
  uint16_t port;
  if (!build_request(&d, url, &host, &port)) return GEMOS_ERR_INVAL;
  if (busy) return GEMOS_ERR_BUSY;
  busy = 1;
  d.payload = kalloc(BODY_LIMIT + HEADER_LIMIT);
  int result = d.payload ? download_file(&d, &host, port) : GEMOS_ERR_NOMEM;
  if (d.pcb) abort_download(&d);
  if (dhcp_started && !dhcp_supplied_address(&nic)) {
    dhcp_release_and_stop(&nic);
    etharp_cleanup_netif(&nic);
    dhcp_started = 0;
  }
  if (result == GEMOS_OK) result = save_response(&d, path);
  if (d.payload) kfree(d.payload);
  busy = 0;
  return result;
}
