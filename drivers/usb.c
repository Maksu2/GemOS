/*
 * USB sticks (drivers/usb.h): enumeration on the root ports of the OHCI
 * controller and the Bulk-Only Transport of the mass storage class.
 *
 * Enumeration, the same every time a caller begins: reset the port, read
 * the first 8 bytes of the device descriptor at address 0 (they hold the
 * packet size of endpoint 0), SET_ADDRESS 1, read the device and the
 * configuration descriptors, find an interface of class 8 (mass storage)
 * with protocol 0x50 (Bulk-Only) and its bulk IN and OUT endpoints,
 * SET_CONFIGURATION.
 *
 * Bulk-Only: every SCSI command is a 31-byte Command Block Wrapper on the
 * OUT endpoint, the data, and a 13-byte Command Status Wrapper on the IN
 * endpoint. A stalled endpoint gets CLEAR_FEATURE(ENDPOINT_HALT); a CSW
 * that makes no sense, the Bulk-Only Mass Storage Reset.
 */

#include "usb.h"

#include "ohci.h"
#include "pit.h"
#include "serial.h"
#include <stddef.h>
#include <string.h>

#define ADDRESS 1

#define REQUEST_GET_DESCRIPTOR 6
#define REQUEST_SET_ADDRESS 5
#define REQUEST_SET_CONFIGURATION 9
#define REQUEST_CLEAR_FEATURE 1
#define REQUEST_MASS_STORAGE_RESET 0xFF
#define DESCRIPTOR_DEVICE 1
#define DESCRIPTOR_CONFIGURATION 2
#define DESCRIPTOR_INTERFACE 4
#define DESCRIPTOR_ENDPOINT 5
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
#define DATA_TIMEOUT_MS 10000U

typedef struct {
  uint8_t max_packet0;
  uint8_t interface;
  uint8_t in_endpoint;
  uint8_t out_endpoint;
  uint16_t in_packet;
  uint16_t out_packet;
  uint8_t configuration;
} stick_t;

static uint8_t buffer[256] __attribute__((aligned(16)));
static uint8_t cbw[32] __attribute__((aligned(16)));
static uint8_t csw[16] __attribute__((aligned(16)));
static int present;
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

void usb_init(void) { present = ohci_init(); }

/* -- control requests -------------------------------------------------------- */

static int control(uint8_t address, uint8_t type, uint8_t request,
                   uint16_t value, uint16_t index, void *data, uint16_t length,
                   uint32_t *done) {
  uint8_t setup[8] = {type,
                      request,
                      (uint8_t)value,
                      (uint8_t)(value >> 8),
                      (uint8_t)index,
                      (uint8_t)(index >> 8),
                      (uint8_t)length,
                      (uint8_t)(length >> 8)};

  return ohci_control(address, address ? stick.max_packet0 : 8, setup, data,
                      length, done);
}

static int get_descriptor(uint8_t address, uint8_t type, uint16_t length,
                          uint32_t *done) {
  return control(address, 0x80, REQUEST_GET_DESCRIPTOR,
                 (uint16_t)(type << 8), 0, buffer, length, done);
}

static int clear_halt(uint8_t endpoint) {
  return control(ADDRESS, 0x02, REQUEST_CLEAR_FEATURE, 0, endpoint, NULL, 0,
                 NULL);
}

/* The configuration descriptor and what follows it: an interface of a
 * Bulk-Only stick and its two bulk endpoints. */
static int find_interface(uint32_t length) {
  int in_interface = 0;
  uint32_t at = 0;

  stick.configuration = buffer[5];
  stick.in_endpoint = 0;
  stick.out_endpoint = 0;
  while (at + 2U <= length && buffer[at] >= 2U) {
    const uint8_t *d = buffer + at;

    if (at + d[0] > length) {
      break;
    }
    if (d[1] == DESCRIPTOR_INTERFACE && d[0] >= 9U) {
      if (stick.in_endpoint && stick.out_endpoint) {
        break; /* found already */
      }
      in_interface = d[5] == CLASS_MASS_STORAGE &&
                     d[7] == PROTOCOL_BULK_ONLY && d[3] == 0U;
      stick.interface = d[2];
      stick.in_endpoint = 0;
      stick.out_endpoint = 0;
    } else if (d[1] == DESCRIPTOR_ENDPOINT && d[0] >= 7U && in_interface &&
               (d[3] & 3U) == 2U) {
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
  return stick.in_endpoint != 0U && stick.out_endpoint != 0U;
}

static void log_device(int port, const char *what) {
  serial_print("[USB] Port ");
  serial_print_dec((uint32_t)port + 1U);
  serial_print(": ");
  serial_print(what);
  serial_print("\n");
}

/* Reset the port and set up the device on it as a stick at ADDRESS. */
static int enumerate(int port) {
  uint32_t done;
  uint32_t total;
  int low_speed;
  int result = ohci_port_reset(port, &low_speed);

  if (result != USB_OK) {
    return result;
  }
  if (low_speed) {
    log_device(port, "a low-speed device (keyboard or mouse), not a stick");
    return USB_ERR_UNSUPPORTED;
  }
  stick.max_packet0 = 8;
  result = get_descriptor(0, DESCRIPTOR_DEVICE, 8, &done);
  if (result != USB_OK || done < 8U) {
    log_device(port, "no answer to GET_DESCRIPTOR");
    return result != USB_OK ? result : USB_ERR_IO;
  }
  stick.max_packet0 = buffer[7] ? buffer[7] : 8;
  result = control(0, 0x00, REQUEST_SET_ADDRESS, ADDRESS, 0, NULL, 0, NULL);
  if (result != USB_OK) {
    return result;
  }
  result = ohci_sleep(10); /* SET_ADDRESS recovery */
  if (result == USB_OK) {
    result = get_descriptor(ADDRESS, DESCRIPTOR_DEVICE, 18, &done);
  }
  if (result != USB_OK) {
    return result;
  }
  if (buffer[4] == CLASS_HUB) {
    log_device(port, "a USB hub: plug the stick in without one");
    return USB_ERR_UNSUPPORTED;
  }
  result = get_descriptor(ADDRESS, DESCRIPTOR_CONFIGURATION, 9, &done);
  if (result != USB_OK || done < 9U) {
    return result != USB_OK ? result : USB_ERR_IO;
  }
  total = le16(buffer + 2);
  if (total > sizeof(buffer)) {
    total = sizeof(buffer);
  }
  result = get_descriptor(ADDRESS, DESCRIPTOR_CONFIGURATION, (uint16_t)total,
                          &done);
  if (result != USB_OK) {
    return result;
  }
  if (!find_interface(done)) {
    log_device(port, "a USB device that is not a stick (mass storage, "
                     "Bulk-Only)");
    return USB_ERR_UNSUPPORTED;
  }
  result = control(ADDRESS, 0x00, REQUEST_SET_CONFIGURATION,
                   stick.configuration, 0, NULL, 0, NULL);
  if (result != USB_OK) {
    return result;
  }
  ohci_bulk_open(ADDRESS, stick.in_endpoint, stick.in_packet,
                 stick.out_endpoint, stick.out_packet);
  return USB_OK;
}

/* -- Bulk-Only Transport ----------------------------------------------------- */

static void reset_recovery(void) {
  (void)control(ADDRESS, 0x21, REQUEST_MASS_STORAGE_RESET, 0, stick.interface,
                NULL, 0, NULL);
  (void)clear_halt(stick.in_endpoint);
  (void)clear_halt(stick.out_endpoint);
  ohci_bulk_reset_toggle(1);
  ohci_bulk_reset_toggle(0);
}

static int read_csw(uint32_t *done) {
  int result = ohci_bulk(1, csw, 13, done, DATA_TIMEOUT_MS);

  if (result == USB_ERR_STALL) {
    (void)clear_halt(stick.in_endpoint);
    ohci_bulk_reset_toggle(1);
    result = ohci_bulk(1, csw, 13, done, DATA_TIMEOUT_MS);
  }
  return result;
}

/* One SCSI command with up to length bytes from the stick. USB_OK,
 * CHECK_CONDITION (the stick says the command failed) or an error. */
static int scsi(const uint8_t *command, uint8_t command_length, void *data,
                uint32_t length) {
  uint32_t done;
  uint32_t signature;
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

  result = ohci_bulk(0, cbw, 31, &done, DATA_TIMEOUT_MS);
  if (result != USB_OK) {
    if (result != USB_ERR_STOPPED) {
      reset_recovery();
    }
    return result == USB_ERR_STALL ? USB_ERR_IO : result;
  }
  if (length > 0U) {
    result = ohci_bulk(1, data, length, &done, DATA_TIMEOUT_MS);
    if (result == USB_ERR_STALL) {
      (void)clear_halt(stick.in_endpoint); /* then the CSW says why */
      ohci_bulk_reset_toggle(1);
    } else if (result != USB_OK) {
      if (result != USB_ERR_STOPPED) {
        reset_recovery();
      }
      return result;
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
    return USB_OK;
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
    result = ohci_sleep(100);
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
  serial_print("[USB] Port ");
  serial_print_dec((uint32_t)port + 1U);
  serial_print(": ");
  log_text(buffer + 8, 8);   /* vendor */
  serial_print(" ");
  log_text(buffer + 16, 16); /* product */
  serial_print(", ");
  result = wait_until_ready();
  if (result == USB_OK) {
    result = scsi(capacity, 10, buffer, 8);
    result = result == CHECK_CONDITION ? USB_ERR_IO : result;
  }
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
  disk_sectors = be32(buffer) + 1U;
  serial_print_dec(disk_sectors / 2048U);
  serial_print(" MB\n");
  return USB_OK;
}

int usb_disk_begin(void) {
  int result = USB_ERR_NO_DEVICE;

  if (!present) {
    return USB_ERR_NO_CONTROLLER;
  }
  if (busy) {
    return USB_ERR_BUSY;
  }
  busy = 1;
  ready = 0;
  for (int port = 0; port < ohci_ports(); ++port) {
    int tried;

    if (!ohci_port_connected(port)) {
      continue;
    }
    tried = enumerate(port);
    if (tried == USB_OK) {
      tried = open_disk(port);
    }
    if (tried == USB_OK) {
      ready = 1;
      return USB_OK;
    }
    if (tried == USB_ERR_STOPPED) {
      result = tried;
      break;
    }
    /* keep the most telling reason */
    if (result == USB_ERR_NO_DEVICE || tried != USB_ERR_UNSUPPORTED) {
      result = tried;
    }
  }
  usb_disk_end();
  return result;
}

uint32_t usb_disk_sectors(void) { return ready ? disk_sectors : 0; }

int usb_disk_read(uint32_t lba, uint32_t count, void *buf) {
  uint8_t *out = (uint8_t *)buf;

  if (!ready) {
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
  case USB_ERR_NO_CONTROLLER: return "no USB controller GemOS knows (OHCI)";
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
