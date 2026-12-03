/*
 * PCI configuration space, mechanism #1 (drivers/pci.h): write the address
 * (enable bit, bus, device, function, register) to 0xCF8, then read or
 * write the register's 32 bits at 0xCFC.
 */

#include "pci.h"

#include "../include/io.h"

#define CONFIG_ADDRESS 0xCF8
#define CONFIG_DATA 0xCFC
#define BUSES 8 /* a laptop of the 1990s: bus 0, a few behind bridges */

#define REG_VENDOR 0x00
#define REG_COMMAND 0x04
#define REG_CLASS 0x08
#define REG_HEADER 0x0C
#define REG_BAR0 0x10

#define COMMAND_MEMORY 0x0002U
#define COMMAND_BUS_MASTER 0x0004U

static uint32_t address(const pci_device_t *dev, uint8_t offset) {
  return 0x80000000U | ((uint32_t)dev->bus << 16) |
         ((uint32_t)dev->device << 11) | ((uint32_t)dev->function << 8) |
         (offset & 0xFCU);
}

uint32_t pci_read32(const pci_device_t *dev, uint8_t offset) {
  outl(CONFIG_ADDRESS, address(dev, offset));
  return inl(CONFIG_DATA);
}

void pci_write32(const pci_device_t *dev, uint8_t offset, uint32_t value) {
  outl(CONFIG_ADDRESS, address(dev, offset));
  outl(CONFIG_DATA, value);
}

uint16_t pci_read16(const pci_device_t *dev, uint8_t offset) {
  return (uint16_t)(pci_read32(dev, offset) >> ((offset & 2U) * 8U));
}

void pci_write16(const pci_device_t *dev, uint8_t offset, uint16_t value) {
  uint32_t word = pci_read32(dev, offset);
  uint32_t shift = (offset & 2U) * 8U;

  word = (word & ~(0xFFFFU << shift)) | ((uint32_t)value << shift);
  pci_write32(dev, offset, word);
}

int pci_walk(int (*visit)(const pci_device_t *, void *), void *context) {
  for (int bus = 0; bus < BUSES; ++bus) {
    for (int device = 0; device < 32; ++device) {
      for (int function = 0; function < 8; ++function) {
        pci_device_t dev = {(uint8_t)bus, (uint8_t)device, (uint8_t)function,
                            0, 0, 0, 0, 0};
        uint32_t id = pci_read32(&dev, REG_VENDOR);
        uint32_t class_reg;

        if ((id & 0xFFFFU) == 0xFFFFU) {
          if (function == 0) {
            break; /* no device here */
          }
          continue;
        }
        class_reg = pci_read32(&dev, REG_CLASS);
        dev.vendor = (uint16_t)id;
        dev.device_id = (uint16_t)(id >> 16);
        dev.class_code = (uint8_t)(class_reg >> 24);
        dev.subclass = (uint8_t)(class_reg >> 16);
        dev.prog_if = (uint8_t)(class_reg >> 8);
        if (visit(&dev, context)) {
          return 1;
        }
        if (function == 0 &&
            (pci_read32(&dev, REG_HEADER) & 0x00800000U) == 0U) {
          break; /* not a multi-function device */
        }
      }
    }
  }
  return 0;
}

typedef struct {
  uint8_t class_code, subclass, prog_if;
  pci_device_t *out;
} pci_search_t;

static int match_class(const pci_device_t *device, void *context) {
  pci_search_t *search = context;
  if (device->class_code != search->class_code ||
      device->subclass != search->subclass || device->prog_if != search->prog_if) {
    return 0;
  }
  *search->out = *device;
  return 1;
}

int pci_find_class(uint8_t class_code, uint8_t subclass, uint8_t prog_if,
                   pci_device_t *out) {
  pci_search_t search = {class_code, subclass, prog_if, out};
  return pci_walk(match_class, &search);
}

uint32_t pci_memory_bar(const pci_device_t *dev, int bar) {
  uint32_t value = pci_read32(dev, (uint8_t)(REG_BAR0 + bar * 4));

  if (value & 1U) {
    return 0; /* I/O space */
  }
  return value & ~0xFU;
}

void pci_enable_memory_and_dma(const pci_device_t *dev) {
  uint16_t command = pci_read16(dev, REG_COMMAND);

  pci_write16(dev, REG_COMMAND,
              (uint16_t)(command | COMMAND_MEMORY | COMMAND_BUS_MASTER));
}
