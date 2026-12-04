/* Polled USB 1.1 UHCI. Each frame visits one queue head. USB core serializes
 * callers; DMA descriptors and the bounce buffer belong only to this driver. */
#include "uhci.h"
#include "../include/io.h"
#include "../kernel/scheduler.h"
#include "pci.h"
#include "pit.h"
#include "serial.h"
#include "usb.h"
#include <string.h>

#define REG_COMMAND 0
#define REG_STATUS 2
#define REG_INTR 4
#define REG_FRAME 6
#define REG_FRBASE 8
#define REG_SOF 12
#define REG_PORT 16
#define PORT_COUNT 2

#define CMD_RUN 0x0001U
#define CMD_RESET 0x0002U
#define CMD_CONFIGURED 0x0040U
#define CMD_MAX_PACKET 0x0080U
#define CMD_NORMAL (CMD_RUN | CMD_CONFIGURED | CMD_MAX_PACKET)
#define STATUS_HALTED 0x0020U

#define PORT_CONNECTED 0x0001U
#define PORT_CONNECT_CHANGE 0x0002U
#define PORT_ENABLED 0x0004U
#define PORT_ENABLE_CHANGE 0x0008U
#define PORT_LOW_SPEED 0x0100U
#define PORT_RESET 0x0200U
#define PORT_CHANGES (PORT_CONNECT_CHANGE | PORT_ENABLE_CHANGE)

#define PCI_COMMAND 4
#define PCI_BUSMASTER 4U
#define PCI_IO 1U
#define PCI_USB_LEGACY 0xc0

#define LINK_END 1U
#define LINK_QH 2U
#define LINK_DEPTH_FIRST 4U
#define TD_ACTIVE (1U << 23)
#define TD_STALLED (1U << 22)
#define TD_ERROR 0x007e0000U
#define TD_ERRORS_ALLOWED (3U << 27)
#define TD_SHORT_DETECT (1U << 29)
#define TD_LENGTH 0x7ffU
#define PID_SETUP 0x2dU
#define PID_IN 0x69U
#define PID_OUT 0xe1U
#define TD_COUNT 256U
#define DMA_BYTES 16384U

typedef struct {
  uint32_t link;
  uint32_t status;
  uint32_t token;
  uint32_t buffer;
} td_t;

typedef struct {
  uint32_t next;
  uint32_t element;
} qh_t;

typedef struct {
  uint8_t address, endpoint, packet, toggle;
} pipe_t;

static uint16_t base;
static pci_device_t controller;
static uint32_t frames[1024] __attribute__((aligned(4096)));
static volatile qh_t queue __attribute__((aligned(16)));
static volatile td_t td[TD_COUNT] __attribute__((aligned(16)));
static uint8_t dma[DMA_BYTES] __attribute__((aligned(4096)));
static pipe_t bulk[2];

static uint16_t reg(unsigned offset) { return (uint16_t)(base + offset); }
static uint32_t phys(const volatile void *address) { return (uint32_t)(uintptr_t)address; }

static int wait_bits(unsigned offset, uint16_t mask, uint16_t want) {
  pit_stopwatch_t watch;
  pit_stopwatch_start(&watch);
  do {
    if ((inw(reg(offset)) & mask) == want) return USB_OK;
  } while (pit_stopwatch_ms(&watch) < 30U);
  return USB_ERR_TIMEOUT;
}

/* Retire a failed/short chain only after stopping DMA. On a broken
 * controller disable bus mastering and leave its private schedule unused. */
static int quiesce(void) {
  outw(reg(REG_COMMAND), 0);
  if (wait_bits(REG_STATUS, STATUS_HALTED, STATUS_HALTED) != USB_OK) {
    pci_write16(&controller, PCI_COMMAND,
                (uint16_t)(pci_read16(&controller, PCI_COMMAND) & ~PCI_BUSMASTER));
    base = 0;
    return USB_ERR_IO;
  }
  queue.element = LINK_END;
  outw(reg(REG_STATUS), 0x1f);
  outw(reg(REG_COMMAND), CMD_NORMAL);
  return USB_OK;
}

int uhci_init(void) {
  if (!pci_find_class(0x0c, 0x03, 0x00, &controller)) return 0;
  uint32_t bar = pci_read32(&controller, 0x20);
  if (!(bar & 1U) || (bar & ~0x1fU) < 0x100U || (bar & ~0x1fU) > 0xffe0U) {
    serial_print("[USB] UHCI has no usable I/O BAR\n");
    return 0;
  }
  base = (uint16_t)(bar & ~0x1fU);
  pci_write16(&controller, PCI_COMMAND,
              (uint16_t)(pci_read16(&controller, PCI_COMMAND) | PCI_IO | PCI_BUSMASTER));
  /* Disable legacy SMI/traps and acknowledge their write-one-to-clear bits. */
  pci_write16(&controller, PCI_USB_LEGACY, 0x8f00);
  outw(reg(REG_INTR), 0);
  outw(reg(REG_COMMAND), 0);
  if (wait_bits(REG_STATUS, STATUS_HALTED, STATUS_HALTED) != USB_OK) goto failed;
  outw(reg(REG_COMMAND), CMD_RESET);
  if (wait_bits(REG_COMMAND, CMD_RESET, 0) != USB_OK) goto failed;

  queue.next = LINK_END;
  queue.element = LINK_END;
  for (unsigned i = 0; i < 1024U; ++i) frames[i] = phys(&queue) | LINK_QH;
  outw(reg(REG_INTR), 0);
  outw(reg(REG_STATUS), 0x1f);
  outw(reg(REG_FRAME), 0);
  outl(reg(REG_FRBASE), phys(frames));
  outb(reg(REG_SOF), 64);
  outw(reg(REG_COMMAND), CMD_NORMAL);
  if (wait_bits(REG_STATUS, STATUS_HALTED, 0) != USB_OK) goto failed;
  serial_print("[USB] UHCI ");
  serial_print_hex(controller.vendor);
  serial_print(":");
  serial_print_hex(controller.device_id);
  serial_print(" at I/O 0x");
  serial_print_hex(base);
  serial_print(", 2 port(s)\n");
  return 1;

failed:
  outw(reg(REG_COMMAND), 0);
  pci_write16(&controller, PCI_COMMAND,
              (uint16_t)(pci_read16(&controller, PCI_COMMAND) & ~PCI_BUSMASTER));
  base = 0;
  serial_print("[USB] The UHCI controller did not start\n");
  return 0;
}

int uhci_ports(void) { return base ? PORT_COUNT : 0; }

static uint16_t port_reg(int port) { return reg(REG_PORT + 2U * (unsigned)port); }

int uhci_port_connected(int port) {
  return port >= 0 && port < uhci_ports() && (inw(port_reg(port)) & PORT_CONNECTED);
}

void uhci_port_disable(int port) {
  if (port >= 0 && port < uhci_ports()) outw(port_reg(port), PORT_CHANGES);
}

int uhci_port_reset(int port, int *low_speed) {
  if (!uhci_port_connected(port)) return USB_ERR_NO_DEVICE;
  uint16_t at = port_reg(port);
  outw(at, PORT_RESET | PORT_CHANGES);
  int result = usb_delay(50);
  outw(at, PORT_CHANGES);
  if (result != USB_OK) return result;
  result = usb_delay(10);
  if (result != USB_OK) return result;
  if (!uhci_port_connected(port)) return USB_ERR_NO_DEVICE;
  outw(at, PORT_ENABLED | PORT_CHANGES);
  uint16_t value = inw(at);
  if (!(value & PORT_ENABLED)) return USB_ERR_IO;
  *low_speed = (value & PORT_LOW_SPEED) != 0U;
  return USB_OK;
}

/* One queue of packets, from/to the private DMA buffer. An IN short packet
 * ends the queue, including in a control transfer whose status is sent by
 * the caller as a separate transaction. */
static int packets(pipe_t *pipe, uint32_t pid, uint32_t length, uint32_t *done,
                   uint32_t timeout_ms) {
  uint32_t count = length ? (length + pipe->packet - 1U) / pipe->packet : 1U;
  uint32_t address = (uint32_t)pipe->address << 8 | (uint32_t)pipe->endpoint << 15;
  uint32_t left = length;
  uint32_t offset = 0;
  uint32_t toggle = pipe->toggle;
  pit_stopwatch_t watch;
  int result = USB_OK;

  for (uint32_t i = 0; i < count; ++i) {
    uint32_t bytes = left < pipe->packet ? left : pipe->packet;
    td[i].link = i + 1U == count ? LINK_END : phys(&td[i + 1]) | LINK_DEPTH_FIRST;
    td[i].status = TD_ACTIVE | TD_ERRORS_ALLOWED | (pid == PID_IN ? TD_SHORT_DETECT : 0U);
    td[i].token = pid | address | toggle << 19 | ((bytes - 1U) & TD_LENGTH) << 21;
    td[i].buffer = bytes ? phys(dma + offset) : 0;
    left -= bytes;
    offset += bytes;
    toggle ^= 1U;
  }
  __asm__ volatile("" ::: "memory");
  queue.element = phys(td);
  *done = 0;
  pit_stopwatch_start(&watch);
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t status;
    while ((status = td[i].status) & TD_ACTIVE) {
      scheduler_preempt_point();
      if (scheduler_kill_pending()) { result = USB_ERR_STOPPED; break; }
      if ((inw(reg(REG_STATUS)) & (STATUS_HALTED | 0x18U)) != 0U) {
        result = USB_ERR_IO;
        break;
      }
      if (pit_stopwatch_ms(&watch) >= timeout_ms) { result = USB_ERR_TIMEOUT; break; }
    }
    if (result != USB_OK) break;
    if (status & TD_ERROR) {
      result = status & TD_STALLED ? USB_ERR_STALL : USB_ERR_IO;
      break;
    }
    uint32_t actual = ((status & TD_LENGTH) + 1U) & TD_LENGTH;
    uint32_t expected = ((td[i].token >> 21) + 1U) & TD_LENGTH;
    if (actual > expected) { result = USB_ERR_IO; break; }
    *done += actual;
    pipe->toggle ^= 1U;
    if (actual < expected) break;
  }
  if (queue.element != LINK_END && quiesce() != USB_OK) return USB_ERR_IO;
  return result;
}

static int transfer(pipe_t *pipe, uint32_t pid, void *data, uint32_t length,
                    uint32_t *done, uint32_t timeout_ms) {
  if (!base) return USB_ERR_NO_CONTROLLER;
  uint32_t max = (uint32_t)pipe->packet * TD_COUNT;
  uint8_t *at = data;
  pit_stopwatch_t watch;
  pit_stopwatch_start(&watch);
  *done = 0;
  do {
    uint32_t chunk = length < max ? length : max;
    uint32_t elapsed = pit_stopwatch_ms(&watch);
    if (elapsed >= timeout_ms) return USB_ERR_TIMEOUT;
    if (chunk && pid != PID_IN) memcpy(dma, at, chunk);
    uint32_t moved;
    int result = packets(pipe, pid, chunk, &moved, timeout_ms - elapsed);
    if (result != USB_OK) return result;
    if (moved && pid == PID_IN) memcpy(at, dma, moved);
    *done += moved;
    if (moved < chunk || length == chunk) return USB_OK;
    at += chunk;
    length -= chunk;
  } while (length);
  return USB_OK;
}

int uhci_control(uint8_t address, uint8_t max_packet, const uint8_t *setup,
                 void *data, uint32_t length, uint32_t *done, uint32_t timeout_ms) {
  pipe_t pipe = {address, 0, max_packet, 0};
  uint32_t moved, actual = 0;
  int in = (setup[0] & 0x80U) != 0U;
  pit_stopwatch_t watch;
  pit_stopwatch_start(&watch);
  int result = transfer(&pipe, PID_SETUP, (void *)setup, 8, &moved, timeout_ms);
  if (result == USB_OK && moved != 8U) result = USB_ERR_IO;
  if (result == USB_OK && length) {
    uint32_t elapsed = pit_stopwatch_ms(&watch);
    if (elapsed >= timeout_ms) return USB_ERR_TIMEOUT;
    result = transfer(&pipe, in ? PID_IN : PID_OUT, data, length, &actual, timeout_ms - elapsed);
  }
  if (result == USB_OK) {
    uint32_t elapsed = pit_stopwatch_ms(&watch);
    if (elapsed >= timeout_ms) return USB_ERR_TIMEOUT;
    pipe.toggle = 1;
    result = transfer(&pipe, in && length ? PID_OUT : PID_IN, NULL, 0,
                      &moved, timeout_ms - elapsed);
  }
  if (done) *done = actual;
  return result;
}

void uhci_bulk_open(uint8_t address, uint8_t in_endpoint, uint16_t in_packet,
                    uint8_t out_endpoint, uint16_t out_packet) {
  bulk[1] = (pipe_t){address, (uint8_t)(in_endpoint & 15U), (uint8_t)in_packet, 0};
  bulk[0] = (pipe_t){address, (uint8_t)(out_endpoint & 15U), (uint8_t)out_packet, 0};
}

void uhci_bulk_reset_toggle(int in) { bulk[!!in].toggle = 0; }

int uhci_bulk(int in, void *data, uint32_t length, uint32_t *done,
              uint32_t timeout_ms) {
  return transfer(&bulk[!!in], in ? PID_IN : PID_OUT, data, length, done, timeout_ms);
}
