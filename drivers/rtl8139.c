#include "rtl8139.h"

#include "pci.h"
#include "drivers/pit.h"
#include "kernel/scheduler.h"
#include <io.h>
#include <string.h>

enum {
  TX_STATUS = 0x10, TX_ADDRESS = 0x20, RX_ADDRESS = 0x30,
  COMMAND = 0x37, RX_READ = 0x38, IRQ_MASK = 0x3c, IRQ_STATUS = 0x3e,
  TX_CONFIG = 0x40, RX_CONFIG = 0x44, CONFIG_1 = 0x52,
  RESET = 0x10, ENABLE_RX_TX = 0x0c, RX_EMPTY = 1,
  RX_RING = 8192, DMA_FRAME = 1536, TX_COUNT = 4,
};

/* GemOS maps kernel static RAM at its physical addresses, also for DMA.
 * RX wrap is configured to spill a whole frame beyond the nominal ring. */
static _Alignas(256) uint8_t rx[RX_RING + 16 + DMA_FRAME];
static _Alignas(16) uint8_t tx[TX_COUNT][DMA_FRAME];
static uint16_t io, rx_offset;
static uint8_t tx_slot;

static int find_card(const pci_device_t *device, void *result) {
  if (device->vendor != 0x10ec || device->device_id != 0x8139) return 0;
  *(pci_device_t *)result = *device;
  return 1;
}

int rtl8139_open(uint8_t mac[6]) {
  if (io == 0) {
    pci_device_t device;
    if (!pci_walk(find_card, &device)) return 0;
    uint32_t bar = pci_read32(&device, 0x10);
    if (!(bar & 1) || bar < 0x101 || bar > 0xff01) return 0;
    uint16_t port = (uint16_t)(bar & ~3U);
    pci_write16(&device, 4, pci_read16(&device, 4) | 5U);
    outb(port + CONFIG_1, 0);
    outb(port + COMMAND, RESET);
    uint64_t deadline = timer_get_ticks() + 100;
    while (inb(port + COMMAND) & RESET) {
      if (timer_get_ticks() >= deadline) return 0;
      scheduler_preempt_point();
    }

    io = port;
    outw(io + IRQ_MASK, 0);
    outl(io + RX_ADDRESS, (uintptr_t)rx);
    for (unsigned i = 0; i < TX_COUNT; ++i)
      outl(io + TX_ADDRESS + 4U * i, (uintptr_t)tx[i]);
    outb(io + COMMAND, ENABLE_RX_TX);
    outl(io + TX_CONFIG, (3U << 24) | (6U << 8));
    outl(io + RX_CONFIG, (7U << 13) | (6U << 8) | 0x8aU);
    outw(io + IRQ_STATUS, 0xffff);
  }
  for (unsigned i = 0; i < 6; ++i) mac[i] = inb(io + i);
  return 1;
}

int rtl8139_send(const void *frame, uint16_t length) {
  if (!io || length > RTL8139_FRAME_MAX) return 0;
  uint16_t status = io + TX_STATUS + 4U * tx_slot;
  if (!(inl(status) & (1U << 13))) return 0;
  memcpy(tx[tx_slot], frame, length);
  if (length < 60) {
    memset(tx[tx_slot] + length, 0, 60 - length);
    length = 60;
  }
  __asm__ volatile("" ::: "memory");
  outl(status, length);
  tx_slot = (tx_slot + 1U) % TX_COUNT;
  return 1;
}

static void reset_receive(void) {
  outb(io + COMMAND, 4);
  rx_offset = 0;
  outl(io + RX_ADDRESS, (uintptr_t)rx);
  outb(io + COMMAND, ENABLE_RX_TX);
  outl(io + RX_CONFIG, (7U << 13) | (6U << 8) | 0x8aU);
  outw(io + IRQ_STATUS, 0xffff);
}

uint16_t rtl8139_receive(void *frame) {
  if (!io || (inb(io + COMMAND) & RX_EMPTY)) return 0;
  volatile const uint8_t *header = rx + rx_offset;
  uint16_t status = header[0] | (uint16_t)header[1] << 8;
  uint16_t length = header[2] | (uint16_t)header[3] << 8;
  if (length == 0xfff0) return 0; /* DMA in progress. */
  if (length < 18 || length > RTL8139_FRAME_MAX + 4U) {
    reset_receive();
    return 0;
  }
  __asm__ volatile("" ::: "memory");
  if ((status & 0x3fU) == 1U)
    memcpy(frame, rx + rx_offset + 4U, length - 4U);
  rx_offset = (rx_offset + length + 7U) & (RX_RING - 4U);
  outw(io + RX_READ, rx_offset - 16U);
  outw(io + IRQ_STATUS, 0x0053U);
  return (status & 0x3fU) == 1U ? length - 4U : 0;
}
