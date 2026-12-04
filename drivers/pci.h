#ifndef PCI_H
#define PCI_H

#include <stdint.h>

/*
 * PCI configuration space through configuration mechanism #1 (ports
 * 0xCF8/0xCFC), which every PCI chipset since the mid-1990s has. Enough to
 * find a device by its class and to turn on its memory decoding and bus
 * mastering; the BIOS has already given every device its addresses.
 */

typedef struct {
  uint8_t bus;
  uint8_t device;
  uint8_t function;
  uint16_t vendor;
  uint16_t device_id;
  uint8_t class_code;
  uint8_t subclass;
  uint8_t prog_if;
} pci_device_t;

uint32_t pci_read32(const pci_device_t *dev, uint8_t offset);
void pci_write32(const pci_device_t *dev, uint8_t offset, uint32_t value);
uint16_t pci_read16(const pci_device_t *dev, uint8_t offset);
void pci_write16(const pci_device_t *dev, uint8_t offset, uint16_t value);

/* Visit functions on buses 0-7. A nonzero visitor result stops the walk. */
int pci_walk(int (*visit)(const pci_device_t *device, void *), void *context);

/* The first device (bus 0-7) of that class, subclass and programming
 * interface: 1 and *out filled in, or 0. */
int pci_find_class(uint8_t class_code, uint8_t subclass, uint8_t prog_if,
                   pci_device_t *out);

/* Base address register 0-5 as a memory address (0 when it is an I/O BAR
 * or empty). */
uint32_t pci_memory_bar(const pci_device_t *dev, int bar);

/* Command register: memory space and bus master on. */
void pci_enable_memory_and_dma(const pci_device_t *dev);

#endif
