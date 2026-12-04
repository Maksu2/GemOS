/* Bounded full-speed USB BOT enumeration and I/O over OHCI and UHCI. */

#include "usb.h"

#include "ohci.h"
#include "uhci.h"
#include "../kernel/scheduler.h"
#include "pit.h"
#include "serial.h"
#include <stddef.h>
#include <string.h>

#define REQUEST_GET_DESCRIPTOR 6
#define REQUEST_SET_ADDRESS 5
#define REQUEST_SET_CONFIGURATION 9
#define REQUEST_GET_STATUS 0
#define REQUEST_SET_FEATURE 3
#define REQUEST_CLEAR_FEATURE 1
#define REQUEST_MASS_STORAGE_RESET 0xFF
#define DESCRIPTOR_DEVICE 1
#define DESCRIPTOR_CONFIGURATION 2
#define DESCRIPTOR_INTERFACE 4
#define DESCRIPTOR_ENDPOINT 5
#define DESCRIPTOR_HUB 0x29
#define CLASS_HUB 9
#define CLASS_MASS_STORAGE 8
#define PROTOCOL_BULK_ONLY 0x50

#define SCSI_TEST_UNIT_READY 0x00
#define SCSI_REQUEST_SENSE 0x03
#define SCSI_INQUIRY 0x12
#define SCSI_READ_CAPACITY 0x25
#define SCSI_READ_10 0x28
#define SENSE_NOT_READY 0x02
#define SENSE_UNIT_ATTENTION 0x06
#define ASC_NO_MEDIUM 0x3A

#define CBW_SIGNATURE 0x43425355U /* "USBC" */
#define CSW_SIGNATURE 0x53425355U /* "USBS" */
#define CSW_PASSED 0
#define CSW_FAILED 1
#define CHECK_CONDITION 1 /* scsi() only: the command failed (CSW status 1) */

#define READ_CHUNK 32U /* sectors per READ(10): 16 KB, 4 TDs */
#define READ_RETRIES 3
#define READY_TIMEOUT_MS 10000U
#define DATA_TIMEOUT_MS 3500U
#define CONTROL_TIMEOUT_MS 1000U
#define SCAN_TIMEOUT_MS 15000U
#define MAX_ADDRESSES 16U
#define MAX_HUBS_DEEP 2U
#define MAX_HUB_PORTS 8U
#define PORT_POWER 8U
#define PORT_ENABLE 1U
#define PORT_RESET 4U
#define C_PORT_RESET 20U
#define PORT_CONNECTED 1U
#define PORT_ENABLED 2U
#define PORT_OVER_CURRENT 8U
#define PORT_WRONG_SPEED 0x0600U
#define PORT_RESET_CHANGED 0x0010U

typedef struct {
  uint8_t address, packet;
} node_t;

typedef struct {
  const char *name;
  int (*init)(void);
  int (*ports)(void);
  int (*connected)(int);
  int (*reset)(int, int *);
  void (*disable)(int);
  int (*control)(uint8_t, uint8_t, const uint8_t *, void *, uint32_t, uint32_t *,
                 uint32_t);
  void (*bulk_open)(uint8_t, uint8_t, uint16_t, uint8_t, uint16_t);
  void (*toggle_reset)(int);
  int (*bulk)(int, void *, uint32_t, uint32_t *, uint32_t);
} host_t;

static const host_t hosts[] = {
    {"OHCI", ohci_init, ohci_ports, ohci_port_connected, ohci_port_reset,
     ohci_port_disable, ohci_control, ohci_bulk_open, ohci_bulk_reset_toggle, ohci_bulk},
    {"UHCI", uhci_init, uhci_ports, uhci_port_connected, uhci_port_reset,
     uhci_port_disable, uhci_control, uhci_bulk_open, uhci_bulk_reset_toggle, uhci_bulk},
};

typedef struct {
  int root;
  unsigned depth;
  node_t hubs[MAX_HUBS_DEEP];
  uint8_t ports[MAX_HUBS_DEEP];
} route_t;

typedef struct {
  node_t node;
  uint8_t interface;
  uint8_t in_endpoint;
  uint8_t out_endpoint;
  uint16_t in_packet;
  uint16_t out_packet;
  uint8_t configuration;
} stick_t;

static uint8_t buffer[512] __attribute__((aligned(16)));
static uint8_t cbw[32] __attribute__((aligned(16)));
static uint8_t csw[16] __attribute__((aligned(16)));
static unsigned present;
static const host_t *host;
static route_t path;
static unsigned next_address;
static int scanning;
static uint32_t scan_start;
static int busy;
static int ready;
static stick_t stick;
static uint32_t tag;
static uint32_t disk_sectors;

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static uint32_t be32(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | p[3];
}

void usb_init(void) {
  for (unsigned i = 0; i < sizeof(hosts) / sizeof(hosts[0]); ++i)
    if (hosts[i].init()) present |= 1U << i;
}

static uint32_t remaining(uint32_t maximum) {
  if (!scanning) return maximum;
  uint32_t used = (uint32_t)timer_get_ticks() - scan_start;
  if (used >= SCAN_TIMEOUT_MS) return 0;
  uint32_t left = SCAN_TIMEOUT_MS - used;
  return maximum < left ? maximum : left;
}

int usb_delay(uint32_t ms) {
  uint32_t allowed = remaining(ms);
  uint32_t start = (uint32_t)timer_get_ticks();
  while ((uint32_t)timer_get_ticks() - start < allowed) {
    scheduler_preempt_point();
    if (scheduler_kill_pending()) return USB_ERR_STOPPED;
  }
  return allowed == ms ? USB_OK : USB_ERR_TIMEOUT;
}

static int control(node_t node, uint8_t type, uint8_t request,
                   uint16_t value, uint16_t index, void *data, uint16_t length,
                   uint32_t *done) {
  uint8_t setup[8] = {type, request, (uint8_t)value, (uint8_t)(value >> 8),
                      (uint8_t)index, (uint8_t)(index >> 8),
                      (uint8_t)length, (uint8_t)(length >> 8)};
  uint32_t timeout = remaining(CONTROL_TIMEOUT_MS);
  if (!timeout) return USB_ERR_TIMEOUT;
  return host->control(node.address, node.packet, setup, data, length, done, timeout);
}

static int get_descriptor(node_t node, uint8_t type, uint16_t length,
                          uint32_t *done) {
  return control(node, 0x80, REQUEST_GET_DESCRIPTOR, (uint16_t)(type << 8),
                 0, buffer, length, done);
}

static int clear_halt(uint8_t endpoint) {
  return control(stick.node, 0x02, REQUEST_CLEAR_FEATURE, 0, endpoint,
                 NULL, 0, NULL);
}

static int packet_size(unsigned packet) {
  return packet == 8U || packet == 16U || packet == 32U || packet == 64U;
}

/* The configuration and first supported alternate-zero interface. */
static int find_interface(uint32_t length, int *hub) {
  int in_interface = 0;
  uint32_t at = 0;

  stick.configuration = buffer[5];
  stick.in_endpoint = stick.out_endpoint = 0;
  while (at + 2U <= length) {
    const uint8_t *d = buffer + at;
    if (d[0] < 2U || at + d[0] > length) return 0;
    if (d[1] == DESCRIPTOR_INTERFACE && d[0] >= 9U) {
      if (d[5] == CLASS_HUB && d[3] == 0U) *hub = 1;
      if (stick.in_endpoint && stick.out_endpoint) break;
      in_interface = d[5] == CLASS_MASS_STORAGE &&
                     d[7] == PROTOCOL_BULK_ONLY && d[3] == 0U;
      stick.interface = d[2];
      stick.in_endpoint = stick.out_endpoint = 0;
    } else if (d[1] == DESCRIPTOR_ENDPOINT && d[0] >= 7U && in_interface &&
               (d[3] & 3U) == 2U && (d[2] & 15U) && !(d[2] & 0x70U) &&
               packet_size(le16(d + 4))) {
      if (d[2] & 0x80U) {
        stick.in_endpoint = d[2];
        stick.in_packet = le16(d + 4);
      } else {
        stick.out_endpoint = d[2];
        stick.out_packet = le16(d + 4);
      }
    }
    at += d[0];
  }
  return *hub || (stick.in_endpoint && stick.out_endpoint);
}

static int hub_status(node_t hub, unsigned port, uint16_t *status, uint16_t *changed) {
  uint8_t bytes[4];
  uint32_t moved;
  int result = control(hub, 0xa3, REQUEST_GET_STATUS, 0, (uint16_t)port,
                       bytes, sizeof(bytes), &moved);
  if (result != USB_OK) return result;
  if (moved != sizeof(bytes)) return USB_ERR_IO;
  *status = le16(bytes);
  *changed = le16(bytes + 2);
  return USB_OK;
}

static int hub_feature(node_t hub, unsigned port, uint8_t request, uint16_t feature) {
  return control(hub, 0x23, request, feature, (uint16_t)port, NULL, 0, NULL);
}

static int route_connected(void) {
  if (!host->connected(path.root)) return 0;
  for (unsigned i = 0; i < path.depth; ++i) {
    uint16_t status, changed;
    if (hub_status(path.hubs[i], path.ports[i], &status, &changed) != USB_OK ||
        (status & (PORT_CONNECTED | PORT_ENABLED)) != (PORT_CONNECTED | PORT_ENABLED))
      return 0;
  }
  return 1;
}

static int open_disk(int port);
static int enumerate(unsigned depth);

static int hub_reset(node_t hub, unsigned port) {
  int result = hub_feature(hub, port, REQUEST_SET_FEATURE, PORT_RESET);
  if (result != USB_OK) return result;
  for (unsigned waited = 0; waited < 300; waited += 10) {
    result = usb_delay(10);
    if (result != USB_OK) return result;
    uint16_t status, changed;
    result = hub_status(hub, port, &status, &changed);
    if (result != USB_OK) return result;
    if (!(status & PORT_CONNECTED)) return USB_ERR_NO_DEVICE;
    if (status & (PORT_WRONG_SPEED | PORT_OVER_CURRENT)) return USB_ERR_UNSUPPORTED;
    if ((status & PORT_ENABLED) && (changed & PORT_RESET_CHANGED))
      return hub_feature(hub, port, REQUEST_CLEAR_FEATURE, C_PORT_RESET);
  }
  return USB_ERR_TIMEOUT;
}

static int scan_hub(node_t hub, unsigned depth) {
  uint32_t moved;
  if (depth == MAX_HUBS_DEEP) return USB_ERR_UNSUPPORTED;
  int result = control(hub, 0xa0, REQUEST_GET_DESCRIPTOR, DESCRIPTOR_HUB << 8,
                       0, buffer, 7, &moved);
  if (result != USB_OK) return result;
  if (moved != 7 || buffer[1] != DESCRIPTOR_HUB || buffer[0] < 7 ||
      buffer[2] == 0 || buffer[2] > MAX_HUB_PORTS) return USB_ERR_UNSUPPORTED;
  unsigned ports = buffer[2];
  unsigned power_wait = (unsigned)buffer[5] * 2U + 20U;
  unsigned power_mode = buffer[3] & 3U;
  path.hubs[depth] = hub;
  serial_print("[USB] Full-speed hub, ");
  serial_print_dec(ports);
  serial_print(" port(s)\n");
  if (power_mode < 2) {
    for (unsigned port = 1; port <= ports; ++port) {
      result = hub_feature(hub, port, REQUEST_SET_FEATURE, PORT_POWER);
      if (result != USB_OK) return result;
    }
  }
  result = usb_delay(power_wait);
  if (result != USB_OK) return result;
  int reason = USB_ERR_NO_DEVICE;
  unsigned candidates = 0;
  for (unsigned port = 1; port <= ports; ++port) {
    uint16_t status, changed;
    result = hub_status(hub, port, &status, &changed);
    if (result != USB_OK) return result;
    /* On a repeated scan a sibling may still have last scan's address. */
    if (status & PORT_ENABLED) {
      result = hub_feature(hub, port, REQUEST_CLEAR_FEATURE, PORT_ENABLE);
      if (result != USB_OK) return result;
    }
    if (!(status & PORT_CONNECTED)) continue;
    if (status & (PORT_WRONG_SPEED | PORT_OVER_CURRENT)) {
      if (reason == USB_ERR_NO_DEVICE) reason = USB_ERR_UNSUPPORTED;
      continue;
    }
    candidates |= 1U << port;
  }
  for (unsigned port = 1; port <= ports && next_address <= MAX_ADDRESSES; ++port) {
    if (!(candidates & (1U << port))) continue;
    result = hub_reset(hub, port);
    if (result == USB_OK) {
      path.ports[depth] = (uint8_t)port;
      result = enumerate(depth + 1);
    }
    if (result == USB_OK || result == USB_ERR_STOPPED) return result;
    /* A failed SET_ADDRESS may have left this device answering at zero. */
    int disabled = hub_feature(hub, port, REQUEST_CLEAR_FEATURE, PORT_ENABLE);
    if (disabled != USB_OK && disabled != USB_ERR_NO_DEVICE) return disabled;
    if (reason == USB_ERR_NO_DEVICE || result != USB_ERR_UNSUPPORTED) reason = result;
  }
  return reason;
}

static int enumerate(unsigned depth) {
  if (next_address > MAX_ADDRESSES) return USB_ERR_UNSUPPORTED;
  uint8_t address = (uint8_t)next_address++;
  node_t node = {0, 8};
  uint32_t moved;
  int result = get_descriptor(node, DESCRIPTOR_DEVICE, 8, &moved);
  if (result != USB_OK) return result;
  if (moved != 8 || buffer[0] < 18 || buffer[1] != DESCRIPTOR_DEVICE ||
      !packet_size(buffer[7])) return USB_ERR_UNSUPPORTED;
  node.packet = buffer[7];
  result = control(node, 0, REQUEST_SET_ADDRESS, address,
                   0, NULL, 0, NULL);
  if (result != USB_OK) return result;
  node.address = address;
  result = usb_delay(10);
  if (result != USB_OK) return result;
  result = get_descriptor(node, DESCRIPTOR_DEVICE, 18, &moved);
  if (result != USB_OK) return result;
  if (moved != 18 || buffer[1] != DESCRIPTOR_DEVICE) return USB_ERR_UNSUPPORTED;
  int hub = buffer[4] == CLASS_HUB;
  result = get_descriptor(node, DESCRIPTOR_CONFIGURATION, 9, &moved);
  if (result != USB_OK) return result;
  if (moved != 9 || buffer[0] != 9 || buffer[1] != DESCRIPTOR_CONFIGURATION)
    return USB_ERR_UNSUPPORTED;
  unsigned total = le16(buffer + 2);
  if (total < 9 || total > sizeof(buffer)) return USB_ERR_UNSUPPORTED;
  result = get_descriptor(node, DESCRIPTOR_CONFIGURATION, (uint16_t)total, &moved);
  if (result != USB_OK) return result;
  if (moved != total || buffer[0] != 9 || buffer[1] != DESCRIPTOR_CONFIGURATION ||
      !find_interface(moved, &hub) || !stick.configuration)
    return USB_ERR_UNSUPPORTED;
  result = control(node, 0, REQUEST_SET_CONFIGURATION, stick.configuration,
                   0, NULL, 0, NULL);
  if (result != USB_OK) return result;
  if (hub) return scan_hub(node, depth);

  stick.node = node;
  path.depth = depth;
  host->bulk_open(node.address, stick.in_endpoint, stick.in_packet,
                  stick.out_endpoint, stick.out_packet);
  return open_disk(path.root);
}

static int bulk_transfer(int in, void *data, uint32_t len, uint32_t *done) {
  uint32_t timeout = remaining(DATA_TIMEOUT_MS);
  return timeout ? host->bulk(in, data, len, done, timeout) : USB_ERR_TIMEOUT;
}

/* -- Bulk-Only Transport ----------------------------------------------------- */

static void reset_recovery(void) {
  if (!route_connected()) return;
  (void)control(stick.node, 0x21, REQUEST_MASS_STORAGE_RESET, 0, stick.interface,
                NULL, 0, NULL);
  (void)clear_halt(stick.in_endpoint);
  (void)clear_halt(stick.out_endpoint);
  host->toggle_reset(1);
  host->toggle_reset(0);
}

static int read_csw(uint32_t *done) {
  int result = bulk_transfer(1, csw, 13, done);

  if (result == USB_ERR_STALL) {
    (void)clear_halt(stick.in_endpoint);
    host->toggle_reset(1);
    result = bulk_transfer(1, csw, 13, done);
  }
  return result;
}

/* One SCSI command with up to length bytes from the stick. USB_OK,
 * CHECK_CONDITION (the stick says the command failed) or an error. */
static int scsi(const uint8_t *command, uint8_t command_length, void *data,
                uint32_t length) {
  uint32_t done;
  uint32_t signature;
  uint32_t received = 0;
  int result;

  memset(cbw, 0, sizeof(cbw));
  ++tag;
  memcpy(cbw, &(uint32_t){CBW_SIGNATURE}, 4);
  memcpy(cbw + 4, &tag, 4);
  memcpy(cbw + 8, &length, 4);
  cbw[12] = length > 0U ? 0x80 : 0x00; /* data from the stick */
  cbw[13] = 0;                          /* LUN 0 */
  cbw[14] = command_length;
  memcpy(cbw + 15, command, command_length);

  result = bulk_transfer(0, cbw, 31, &done);
  if (result != USB_OK) {
    if (result != USB_ERR_STOPPED) {
      reset_recovery();
    }
    return result == USB_ERR_STALL ? USB_ERR_IO : result;
  }
  if (done != 31U) return USB_ERR_IO;
  if (length > 0U) {
    result = bulk_transfer(1, data, length, &done);
    if (result == USB_ERR_STALL) {
      (void)clear_halt(stick.in_endpoint); /* then the CSW says why */
      host->toggle_reset(1);
    } else if (result != USB_OK) {
      if (result != USB_ERR_STOPPED) {
        reset_recovery();
      }
      return result;
    } else {
      received = done;
    }
  }
  result = read_csw(&done);
  if (result != USB_OK) {
    if (result != USB_ERR_STOPPED) {
      reset_recovery();
    }
    return result == USB_ERR_STALL ? USB_ERR_IO : result;
  }
  memcpy(&signature, csw, 4);
  if (done != 13U || signature != CSW_SIGNATURE || memcmp(csw + 4, &tag, 4)) {
    reset_recovery();
    return USB_ERR_IO;
  }
  if (csw[12] == CSW_PASSED) {
    uint32_t residue;
    memcpy(&residue, csw + 8, sizeof(residue));
    return received == length && residue == 0U ? USB_OK : USB_ERR_IO;
  }
  if (csw[12] == CSW_FAILED) {
    return CHECK_CONDITION;
  }
  reset_recovery(); /* phase error */
  return USB_ERR_IO;
}

/* TEST UNIT READY until the stick is ready (a card reader without a card
 * never is). */
static int wait_until_ready(void) {
  static const uint8_t test[6] = {SCSI_TEST_UNIT_READY};
  static const uint8_t sense[6] = {SCSI_REQUEST_SENSE, 0, 0, 0, 18, 0};
  pit_stopwatch_t watch;

  pit_stopwatch_start(&watch);
  for (;;) {
    int result = scsi(test, 6, NULL, 0);

    if (result == USB_OK) {
      return USB_OK;
    }
    if (result != CHECK_CONDITION) {
      return result;
    }
    if (scsi(sense, 6, buffer, 18) == USB_OK &&
        (buffer[2] & 0x0FU) == SENSE_NOT_READY && buffer[12] == ASC_NO_MEDIUM) {
      return USB_ERR_NO_DEVICE;
    }
    if (pit_stopwatch_ms(&watch) >= READY_TIMEOUT_MS) {
      return USB_ERR_TIMEOUT;
    }
    result = usb_delay(100);
    if (result != USB_OK) {
      return result;
    }
  }
}

static void log_text(const uint8_t *text, uint32_t length) {
  char part[2] = {0, 0};
  int space = 0;

  for (uint32_t i = 0; i < length; ++i) {
    char c = (char)text[i];

    if (c < 0x20 || c > 0x7E || c == ' ') {
      space = 1;
      continue;
    }
    if (space) {
      serial_print(" ");
      space = 0;
    }
    part[0] = c;
    serial_print(part);
  }
}

/* A stick ready to read: its size, and that its sectors are 512 bytes. */
static int open_disk(int port) {
  static const uint8_t inquiry[6] = {SCSI_INQUIRY, 0, 0, 0, 36, 0};
  static const uint8_t capacity[10] = {SCSI_READ_CAPACITY};
  int result = scsi(inquiry, 6, buffer, 36);

  if (result != USB_OK) {
    return result == CHECK_CONDITION ? USB_ERR_IO : result;
  }
  uint8_t identification[24];
  memcpy(identification, buffer + 8, sizeof(identification));
  result = wait_until_ready();
  if (result == USB_OK) {
    result = scsi(capacity, 10, buffer, 8);
    result = result == CHECK_CONDITION ? USB_ERR_IO : result;
  }

  /* Finish both transfers before starting the line. USB can yield while
   * waiting, allowing the GUI or another process to log in the meantime. */
  serial_print("[USB] Port ");
  serial_print_dec((uint32_t)port + 1U);
  serial_print(": ");
  log_text(identification, 8);
  serial_print(" ");
  log_text(identification + 8, 16);
  serial_print(", ");
  if (result == USB_OK && be32(buffer + 4) != USB_SECTOR_SIZE) {
    serial_print("sectors of ");
    serial_print_dec(be32(buffer + 4));
    serial_print(" bytes, not 512\n");
    return USB_ERR_UNSUPPORTED;
  }
  if (result != USB_OK) {
    serial_print(usb_error(result));
    serial_print("\n");
    return result;
  }
  if (be32(buffer) == UINT32_MAX) {
    serial_print("capacity requires READ CAPACITY(16)\n");
    return USB_ERR_UNSUPPORTED;
  }
  disk_sectors = be32(buffer) + 1U;
  serial_print_dec(disk_sectors / 2048U);
  serial_print(" MB\n");
  return USB_OK;
}

int usb_disk_begin(void) {
  int result = USB_ERR_NO_DEVICE;
  if (!present) return USB_ERR_NO_CONTROLLER;
  if (busy) return USB_ERR_BUSY;
  busy = 1;
  ready = 0;
  scanning = 1;
  scan_start = (uint32_t)timer_get_ticks();
  for (unsigned i = 0; i < sizeof(hosts) / sizeof(hosts[0]); ++i) {
    if (!(present & (1U << i))) continue;
    host = &hosts[i];
    next_address = 1;
    for (int port = 0; port < host->ports(); ++port) host->disable(port);
    for (int port = 0; port < host->ports() && next_address <= MAX_ADDRESSES; ++port) {
      if (!remaining(1)) { result = USB_ERR_TIMEOUT; goto finished; }
      if (!host->connected(port)) continue;
      path.root = port;
      int low_speed;
      int tried = host->reset(port, &low_speed);
      if (tried == USB_OK) tried = low_speed ? USB_ERR_UNSUPPORTED : enumerate(0);
      if (tried == USB_OK) {
        serial_print("[USB] Storage using ");
        serial_print(host->name);
        serial_print(", hub depth ");
        serial_print_dec(path.depth);
        serial_print("\n");
        ready = 1;
        scanning = 0;
        return USB_OK;
      }
      host->disable(port);
      if (tried == USB_ERR_STOPPED) { result = tried; goto finished; }
      if (result == USB_ERR_NO_DEVICE || tried != USB_ERR_UNSUPPORTED) result = tried;
    }
  }
finished:
  scanning = 0;
  usb_disk_end();
  return result;
}

int usb_port_attached(void) {
  for (unsigned i = 0; i < sizeof(hosts) / sizeof(hosts[0]); ++i) {
    if (!(present & (1U << i))) continue;
    const host_t *controller = &hosts[i];
    int ports = controller->ports();
    for (int port = 0; port < ports; ++port) {
      if (controller->connected(port)) return 1;
    }
  }
  return 0;
}

uint32_t usb_disk_sectors(void) { return ready ? disk_sectors : 0; }

int usb_disk_read(uint32_t lba, uint32_t count, void *buf) {
  uint8_t *out = (uint8_t *)buf;

  if (!ready || !host->connected(path.root)) {
    ready = 0;
    return USB_ERR_NO_DEVICE;
  }
  if (lba >= disk_sectors || count > disk_sectors - lba) {
    return USB_ERR_RANGE;
  }
  while (count > 0U) {
    uint32_t n = count < READ_CHUNK ? count : READ_CHUNK;
    uint8_t command[10] = {SCSI_READ_10,         0,
                           (uint8_t)(lba >> 24), (uint8_t)(lba >> 16),
                           (uint8_t)(lba >> 8),  (uint8_t)lba,
                           0,                    (uint8_t)(n >> 8),
                           (uint8_t)n,           0};
    int result = USB_ERR_IO;

    for (int attempt = 0; attempt < READ_RETRIES; ++attempt) {
      result = scsi(command, 10, out, n * USB_SECTOR_SIZE);
      if (result == USB_OK || result == USB_ERR_STOPPED ||
          result == USB_ERR_NO_CONTROLLER) {
        break;
      }
      if (!route_connected()) {
        ready = 0;
        result = USB_ERR_NO_DEVICE;
        break;
      }
      result = USB_ERR_IO;
    }
    if (result != USB_OK) {
      serial_print("[USB] Read failed at sector ");
      serial_print_dec(lba);
      serial_print("\n");
      return result;
    }
    out += n * USB_SECTOR_SIZE;
    lba += n;
    count -= n;
  }
  return USB_OK;
}

void usb_disk_end(void) {
  ready = 0;
  busy = 0;
}

const char *usb_error(int error) {
  switch (error) {
  case USB_OK: return "no error";
  case USB_ERR_NO_CONTROLLER: return "no USB controller GemOS knows (OHCI/UHCI)";
  case USB_ERR_NO_DEVICE: return "no USB stick";
  case USB_ERR_IO: return "the USB stick could not be read";
  case USB_ERR_TIMEOUT: return "the USB stick did not answer in time";
  case USB_ERR_BUSY: return "the USB stick is busy";
  case USB_ERR_RANGE: return "a sector past the end of the USB stick";
  case USB_ERR_STOPPED: return "the process was killed";
  case USB_ERR_UNSUPPORTED: return "a USB device that is no stick GemOS reads";
  default: return "unknown USB error";
  }
}
