#include "acpi.h"
#include "pit.h"
#include "rtc.h"
#include "serial.h"
#include "../kernel/include/boot_info.h"
#include <io.h>
#include <stdint.h>
#include <string.h>

#define SDT_HEADER 36U
#define TABLE_LIMIT (1024U * 1024U)
#define SCI_EN 1U
#define SLP_MASK 0x3c00U
#define SLP_EN 0x2000U

static struct {
  uint16_t pm1a, pm1b, smi;
  uint8_t enable, type_a, type_b;
} s5;

static uint32_t read32(const uint8_t *p) {
  uint32_t value;
  memcpy(&value, p, sizeof(value));
  return value;
}

static bool checksum_ok(const uint8_t *p, uint32_t length) {
  uint8_t sum = 0;
  for (uint32_t i = 0; i < length; ++i) {
    sum += p[i];
  }
  return sum == 0;
}

/* SDTs live in ACPI reclaim/NVS or firmware-reserved memory. SeaBIOS
 * describes the ACPI data at the top of its RAM bank as reserved. Require
 * one complete E820 range, reject addresses beyond the identity RAM map,
 * and allow the conventional legacy BIOS ROM window. */
static bool firmware_range(uint32_t address, uint32_t length) {
  uint64_t end = (uint64_t)address + length;
  if (address >= 0xe0000U && end <= 0x100000U) {
    return true;
  }
  if (address < 0x400U || end > 0x80000000ULL) {
    return false;
  }
  for (uint32_t i = 0; i < boot_info.e820_count; ++i) {
    const e820_entry_t *e = &boot_info.e820[i];
    if (!(e->acpi & 1U) || e->type < 2 || e->type > 4 ||
        address < e->base || end - e->base > e->length) {
      continue;
    }
    if (e->type == 3 || e->type == 4) {
      return true;
    }
    if (address < 0xa0000U && end <= 0xa0000U) {
      return true;
    }
    /* Do not dereference an arbitrary reserved/MMIO hole. */
    for (uint32_t j = 0; j < boot_info.e820_count; ++j) {
      const e820_entry_t *ram = &boot_info.e820[j];
      if (ram->type == E820_USABLE && (ram->acpi & 1U) &&
          ram->base >= 0x100000U && ram->length && e->base >= ram->base &&
          e->base - ram->base == ram->length && end - e->base <= TABLE_LIMIT) {
        return true;
      }
    }
  }
  return false;
}

static const uint8_t *table(uint32_t address, const char *signature,
                            uint32_t *length) {
  if (!address || !firmware_range(address, SDT_HEADER)) {
    return NULL;
  }
  const uint8_t *p = (const uint8_t *)(uintptr_t)address;
  uint32_t size = read32(p + 4);
  if (memcmp(p, signature, 4) || size < SDT_HEADER || size > TABLE_LIMIT ||
      !firmware_range(address, size) || !checksum_ok(p, size)) {
    return NULL;
  }
  *length = size;
  return p;
}

static const uint8_t *scan_rsdp(uint32_t start, uint32_t end) {
  for (uint32_t address = start; address + 20U <= end; address += 16U) {
    const uint8_t *p = (const uint8_t *)(uintptr_t)address;
    if (memcmp(p, "RSD PTR ", 8) || !checksum_ok(p, 20)) {
      continue;
    }
    if (p[15] >= 2) {
      if (end - address < 36U) {
        continue;
      }
      uint32_t size = read32(p + 20);
      if (size < 36 || size > end - address || !checksum_ok(p, size)) {
        continue;
      }
    }
    return p;
  }
  return NULL;
}

/* A static _S5 package measures its length from PkgLength itself, not
 * PackageOp. Sleep types are literal constants in the first two slots. */
static bool aml_byte_integer(const uint8_t **cursor, const uint8_t *end,
                             uint8_t *value) {
  if (*cursor == end) {
    return false;
  }
  const uint8_t *p = *cursor;
  uint8_t op = *p++;
  uint8_t bytes;
  switch (op) {
  case 0: case 1: *value = op; *cursor = p; return true;
  case 0x0a: bytes = 1; break;
  case 0x0b: bytes = 2; break;
  case 0x0c: bytes = 4; break;
  case 0x0e: bytes = 8; break;
  default: return false;
  }
  if ((size_t)(end - p) < bytes || p[0] > 7) {
    return false;
  }
  *value = *p++;
  for (uint8_t i = 1; i < bytes; ++i) {
    if (*p++) {
      return false;
    }
  }
  *cursor = p;
  return true;
}

static const uint8_t *aml_package(const uint8_t **cursor, const uint8_t *end) {
  const uint8_t *start = *cursor;
  if (start == end) {
    return NULL;
  }
  uint8_t lead = *(*cursor)++;
  uint8_t extra = lead >> 6;
  if ((size_t)(end - *cursor) < extra || (extra && (lead & 0x30))) {
    return NULL;
  }
  uint32_t length = lead & (extra ? 0x0f : 0x3f);
  for (uint8_t i = 0; i < extra; ++i) {
    length |= (uint32_t)*(*cursor)++ << (4U + 8U * i);
  }
  return length <= (size_t)(end - start) && length >= (size_t)(*cursor - start)
             ? start + length : NULL;
}

static bool aml_name_char(uint8_t c, bool first) {
  return c == '_' || (c >= 'A' && c <= 'Z') || (!first && c >= '0' && c <= '9');
}

static bool aml_skip_name(const uint8_t **cursor, const uint8_t *end) {
  const uint8_t *p = *cursor;
  if (p < end && *p == 0x5c) { /* RootChar */
    ++p;
  } else {
    while (p < end && *p == 0x5e) { /* ParentPrefixChar */
      ++p;
    }
  }
  if (p == end) {
    return false;
  }
  unsigned segments = 1;
  if (*p == 0) {
    segments = 0;
    ++p;
  } else if (*p == 0x2e) { /* DualNamePrefix */
    segments = 2;
    ++p;
  } else if (*p == 0x2f) { /* MultiNamePrefix */
    ++p;
    if (p == end || !*p) {
      return false;
    }
    segments = *p++;
  }
  if ((size_t)(end - p) < segments * 4U) {
    return false;
  }
  for (unsigned i = 0; i < segments * 4U; ++i) {
    if (!aml_name_char(p[i], i % 4 == 0)) {
      return false;
    }
  }
  *cursor = p + segments * 4U;
  return true;
}

static bool aml_skip_data(const uint8_t **cursor, const uint8_t *end) {
  const uint8_t *p = *cursor;
  if (p == end) {
    return false;
  }
  unsigned bytes;
  switch (*p++) {
  case 0: case 1: case 0xff: bytes = 0; break;
  case 0x0a: bytes = 1; break;
  case 0x0b: bytes = 2; break;
  case 0x0c: bytes = 4; break;
  case 0x0e: bytes = 8; break;
  case 0x0d: /* StringPrefix */
    while (p < end && *p) {
      ++p;
    }
    bytes = 1;
    break;
  case 0x11: case 0x12: case 0x13: /* Buffer, Package, VarPackage */
    p = aml_package(&p, end);
    if (!p) {
      return false;
    }
    bytes = 0;
    break;
  default:
    return aml_skip_name(cursor, end);
  }
  if ((size_t)(end - p) < bytes) {
    return false;
  }
  *cursor = p + bytes;
  return true;
}

typedef struct {
  uint8_t a, b;
  bool found;
} sleep_types_t;

static bool aml_sleep_types(const uint8_t **cursor, const uint8_t *end,
                            sleep_types_t *types) {
  if (*cursor == end || *(*cursor)++ != 0x12 || types->found) {
    return false;
  }
  const uint8_t *limit = aml_package(cursor, end);
  if (!limit || *cursor == limit) {
    return false;
  }
  uint8_t elements = *(*cursor)++;
  if (elements < 2 || elements > 4 || !aml_byte_integer(cursor, limit, &types->a) ||
      !aml_byte_integer(cursor, limit, &types->b)) {
    return false;
  }
  for (uint8_t i = 2; i < elements; ++i) {
    uint8_t reserved;
    if (!aml_byte_integer(cursor, limit, &reserved) || reserved) {
      return false;
    }
  }
  types->found = *cursor == limit;
  return types->found;
}

/* Walk static declarations in the root namespace and Scope(\\). Never
 * search inside raw Buffer data, method bodies or a different namespace.
 * Firmware that needs AML execution to produce _S5 uses the APM fallback. */
static bool aml_root(const uint8_t *p, const uint8_t *end, unsigned depth,
                     sleep_types_t *types) {
  if (depth > 8) {
    return false;
  }
  while (p < end) {
    uint8_t op = *p++;
    if (op == 0x08) { /* NameOp */
      const uint8_t *name = p;
      if (!aml_skip_name(&p, end)) {
        return false;
      }
      name += *name == 0x5c;
      bool s5_name = p - name == 4 && memcmp(name, "_S5_", 4) == 0;
      if (!(s5_name ? aml_sleep_types(&p, end, types) : aml_skip_data(&p, end))) {
        return false;
      }
      continue;
    }
    if (op == 0x06 || op == 0x15) { /* Alias or External */
      if (!aml_skip_name(&p, end)) {
        return false;
      }
      if (op == 0x06) {
        if (!aml_skip_name(&p, end)) {
          return false;
        }
      } else if ((size_t)(end - p) >= 2) {
        p += 2;
      } else {
        return false;
      }
      continue;
    }
    if (op == 0x10 || op == 0x14 || (op >= 0xa0 && op <= 0xa2)) {
      const uint8_t *limit = aml_package(&p, end);
      if (!limit) {
        return false;
      }
      if (op == 0x10) { /* Only a root Scope is a source of _S5. */
        const uint8_t *scope = p;
        if (!aml_skip_name(&p, limit)) {
          return false;
        }
        if (p - scope == 2 && scope[0] == 0x5c && scope[1] == 0 &&
            !aml_root(p, limit, depth + 1, types)) {
          return false;
        }
      }
      p = limit;
      continue;
    }
    if (op == 0xa3) { /* Noop */
      continue;
    }
    if (op != 0x5b || p == end) {
      return false;
    }
    op = *p++;
    if (op >= 0x81 && op <= 0x87) { /* Field, Device, Processor, etc. */
      p = aml_package(&p, end);
      if (!p) {
        return false;
      }
      continue;
    }
    if ((op != 0x01 && op != 0x02 && op != 0x80 && op != 0x88) ||
        !aml_skip_name(&p, end)) {
      return false;
    }
    if (op == 0x01 || op == 0x80) { /* Mutex or OperationRegion */
      if (p == end) {
        return false;
      }
      ++p;
    }
    unsigned args = op == 0x80 ? 2 : op == 0x88 ? 3 : 0;
    while (args--) {
      if (!aml_skip_data(&p, end)) {
        return false;
      }
    }
  }
  return true;
}

static uint16_t control_port(const uint8_t *fadt, uint32_t length,
                             uint32_t legacy, uint32_t extended) {
  if (length >= extended + 12 &&
      (read32(fadt + extended + 4) || read32(fadt + extended + 8))) {
    const uint8_t *gas = fadt + extended;
    uint32_t port = read32(gas + 4);
    return gas[0] == 1 && gas[1] >= 16 && gas[2] == 0 &&
                   (gas[3] == 0 || gas[3] == 2) && !read32(gas + 8) &&
                   port >= 0x100U && port <= 0xfffeU && !(port & 1U) ? (uint16_t)port : 0;
  }
  uint32_t port = read32(fadt + legacy);
  return port >= 0x100U && port <= 0xfffeU && !(port & 1U) ? (uint16_t)port : 0;
}

void acpi_init(void) {
  uint16_t ebda_segment;
  /* BIOS data area, physical 0x40e. Use an asm load for low memory. */
  __asm__ volatile("movw 0x40e, %0" : "=r"(ebda_segment));
  uint32_t ebda = (uint32_t)ebda_segment << 4;
  const uint8_t *rsdp = ebda >= 0x80000U && ebda <= 0x9fc00U
                            ? scan_rsdp(ebda, ebda + 1024U) : NULL;
  if (!rsdp) {
    rsdp = scan_rsdp(0xe0000U, 0x100000U);
  }
  if (!rsdp) {
    return;
  }
  uint32_t size;
  uint32_t step = 4;
  const uint8_t *root = table(read32(rsdp + 16), "RSDT", &size);
  if (!root && rsdp[15] >= 2 && read32(rsdp + 28) == 0) {
    root = table(read32(rsdp + 24), "XSDT", &size);
    step = 8;
  }
  if (!root || (size - SDT_HEADER) % step) {
    return;
  }
  for (uint32_t offset = SDT_HEADER; offset < size; offset += step) {
    if (step == 8 && read32(root + offset + 4)) {
      continue;
    }
    uint32_t n;
    const uint8_t *fadt = table(read32(root + offset), "FACP", &n);
    if (!fadt) {
      continue;
    }
    if (n > 108) {
      rtc_set_century_register(fadt[108]);
    }
    if (n < 116 || fadt[89] < 2 || (read32(fadt + 112) & (1U << 20))) {
      continue;
    }
    uint16_t a = control_port(fadt, n, 64, 172);
    uint16_t b = control_port(fadt, n, 68, 184);
    bool has_b = read32(fadt + 68) || (n >= 196 &&
                 (read32(fadt + 188) || read32(fadt + 192)));
    if (!a || (has_b && (!b || b == a))) {
      continue;
    }
    uint32_t aml_size;
    const uint8_t *aml = NULL;
    if (n >= 148 && !read32(fadt + 144)) {
      aml = table(read32(fadt + 140), "DSDT", &aml_size);
    }
    if (!aml) {
      aml = table(read32(fadt + 40), "DSDT", &aml_size);
    }
    sleep_types_t types = {0};
    if (!aml || !aml_root(aml + SDT_HEADER, aml + aml_size, 0, &types) || !types.found) {
      continue;
    }
    s5.type_a = types.a;
    s5.type_b = types.b;
    s5.pm1a = a;
    s5.pm1b = b;
    uint32_t smi = read32(fadt + 48);
    s5.smi = smi <= 0xffffU ? (uint16_t)smi : 0;
    s5.enable = fadt[52];
    serial_print("[POWER] ACPI S5 from BIOS tables\n");
    return;
  }
}

bool acpi_enter_s5(void) {
  if (!s5.pm1a) {
    return false;
  }
  uint16_t a = inw(s5.pm1a);
  if (a == 0xffffU) {
    return false;
  }
  if (!(a & SCI_EN)) {
    if (!s5.smi || !s5.enable) {
      return false;
    }
    outb(s5.smi, s5.enable);
    pit_stopwatch_t watch;
    pit_stopwatch_start(&watch);
    do {
      a = inw(s5.pm1a);
    } while (!(a & SCI_EN) && pit_stopwatch_ms(&watch) < 400);
    if (!(a & SCI_EN) || a == 0xffffU) {
      return false;
    }
  }
  uint16_t b = s5.pm1b ? inw(s5.pm1b) : 0;
  if (b == 0xffffU) {
    return false;
  }
  a = (a & ~SLP_MASK) | ((uint16_t)s5.type_a << 10);
  b = (b & ~SLP_MASK) | ((uint16_t)s5.type_b << 10);
  serial_print("[POWER] ACPI S5 requested\n");
  serial_drain();
  outw(s5.pm1a, a);
  if (s5.pm1b) {
    outw(s5.pm1b, b);
  }
  outw(s5.pm1a, a | SLP_EN);
  if (s5.pm1b) {
    outw(s5.pm1b, b | SLP_EN);
  }
  return true;
}
