#include "system_ui.h"
#include "../../drivers/ata.h"
#include "../../drivers/atapi.h"
#include "../../drivers/pci.h"
#include "../../drivers/serial.h"
#include "../../drivers/vbe.h"
#include "../../kernel/app/app_manager.h"
#include "../../kernel/fs/gemfs.h"
#include "../../kernel/gfx/icons.h"
#include "../../kernel/gui/wm/wm.h"
#include "../../kernel/include/boot_info.h"
#include "../../kernel/include/heap.h"
#include "../../kernel/memory/pmm.h"
#include "../../kernel/ui/theme.h"
#include <string.h>

#define PCI_ROWS 12U
#define PCI_LIMIT 96U

static app_t hardware;
static window_t *window;
static pci_device_t devices[PCI_LIMIT];
static unsigned count, offset;
static bool truncated, show_pci;
static char vendor[13], brand[49];
static uint32_t cpu_signature;

static void cpuid(uint32_t leaf, uint32_t regs[4]) {
  __asm__ volatile("cpuid" : "=a"(regs[0]), "=b"(regs[1]), "=c"(regs[2]), "=d"(regs[3])
                   : "a"(leaf), "c"(0));
}

static void read_cpu(void) {
  uint32_t regs[4];
  cpuid(0, regs);
  memcpy(vendor, &regs[1], 4);
  memcpy(vendor + 4, &regs[3], 4);
  memcpy(vendor + 8, &regs[2], 4);
  cpuid(1, regs);
  cpu_signature = regs[0];
  cpuid(0x80000000U, regs);
  if (regs[0] >= 0x80000004U) {
    for (unsigned i = 0; i < 3; ++i) {
      cpuid(0x80000002U + i, regs);
      memcpy(brand + 16 * i, regs, 16);
    }
  }
}

static int add_device(const pci_device_t *device, void *unused) {
  (void)unused;
  if (count == PCI_LIMIT) {
    return 1;
  }
  devices[count++] = *device;
  return 0;
}

static char *append_device(char *end, const pci_device_t *device) {
  end = system_number(end, device->vendor, 16, 4);
  end = system_append(end, ":");
  return system_number(end, device->device_id, 16, 4);
}

static void draw_overview(window_t *w) {
  char line[115];
  const char *model = brand;
  while (*model == ' ') {
    ++model;
  }
  if (*model) {
    system_text(w, 16, 62, model, UI_INK);
  }
  char *end = system_append(line, vendor);
  end = system_append(end, "   CPUID signature 0x");
  system_number(end, cpu_signature, 16, 8);
  system_text(w, 16, 85, line, UI_MUTED);

  end = system_append(line, "Usable RAM   ");
  end = system_mib(end, pmm_usable_kib());
  system_append(end, " MiB (BIOS memory map)");
  system_text(w, 16, 120, line, UI_INK);

  end = system_append(line, "Graphics   VBE 0x");
  end = system_number(end, boot_info.vbe_mode, 16, 3);
  end = system_append(end, "   ");
  end = system_number(end, vbe_get_width(), 10, 1);
  end = system_append(end, " x ");
  end = system_number(end, vbe_get_height(), 10, 1);
  end = system_append(end, "   ");
  end = system_number(end, vbe_get_bpp(), 10, 1);
  system_append(end, " bpp");
  system_text(w, 16, 155, line, UI_INK);
  for (unsigned i = 0; i < count; ++i) {
    if (devices[i].class_code == 3) {
      append_device(system_append(line, "PCI display controller   "), &devices[i]);
      system_text(w, 16, 178, line, UI_MUTED);
      break;
    }
  }
  system_text(w, 16, 220, "IDE disks and optical drives", UI_INK);
  int y = 246;
  for (int i = 0; i < ATA_MAX_DEVICES; ++i) {
    const ata_device_t *drive = ata_get_device(i);
    if (!drive) {
      continue;
    }
    end = system_append(line, "ATA   ");
    end = system_append(end, drive->model);
    end = system_append(end, "   ");
    end = system_mib(end, drive->sectors / 2);
    end = system_append(end, " MiB");
    if (i == gemfs_device()) {
      system_append(end, "   GemFS");
    }
    system_text(w, 16, y, line, UI_MUTED);
    y += 23;
  }
  for (int i = 0; i < atapi_drive_count(); ++i) {
    end = system_append(line, "ATAPI   ");
    end = system_append(end, atapi_model(i));
    end = system_append(end, "   ");
    system_append(end, atapi_position(i));
    system_text(w, 16, y, line, UI_MUTED);
    y += 23;
  }
  if (y == 246) {
    system_text(w, 16, y, "No IDE drives detected.", UI_MUTED);
  }
}

static const char *pci_kind(const pci_device_t *d) {
  switch (d->class_code) {
  case 1: return "Storage";
  case 2: return "Network";
  case 3: return "Display";
  case 4: return "Multimedia";
  case 6: return "Bridge";
  case 0x0c:
    if (d->subclass == 3) {
      return d->prog_if == 0x10 ? "USB OHCI" : "USB";
    }
    break;
  }
  return "Other";
}

static void draw_pci(window_t *w) {
  system_text(w, 16, 60, "Address", UI_MUTED);
  system_text(w, 120, 60, "Vendor:device", UI_MUTED);
  system_text(w, 258, 60, "Class/subclass/interface", UI_MUTED);
  system_text(w, 452, 60, "Type", UI_MUTED);
  for (unsigned i = 0; i < PCI_ROWS && offset + i < count; ++i) {
    const pci_device_t *d = &devices[offset + i];
    char line[23];
    char *end = system_number(line, d->bus, 16, 2);
    end = system_append(end, ":");
    end = system_number(end, d->device, 16, 2);
    end = system_append(end, ".");
    system_number(end, d->function, 16, 1);
    int y = 86 + (int)i * 22;
    system_text(w, 16, y, line, UI_INK);
    append_device(line, d);
    system_text(w, 120, y, line, UI_INK);
    end = system_number(line, d->class_code, 16, 2);
    end = system_append(end, "/");
    end = system_number(end, d->subclass, 16, 2);
    end = system_append(end, "/");
    system_number(end, d->prog_if, 16, 2);
    system_text(w, 258, y, line, UI_INK);
    system_text(w, 452, y, pci_kind(d), UI_INK);
  }
  if (offset) {
    system_button(w, 16, 367, 85, "Previous");
  }
  if (offset + PCI_ROWS < count) {
    system_button(w, 111, 367, 68, "Next");
  }
  if (!count) {
    system_text(w, 16, 88, "No PCI devices found on buses 0 through 7.", UI_MUTED);
  } else {
    system_text(w, 220, 373, truncated ? "First 96 devices on PCI buses 0-7."
                                       : "PCI buses 0-7.", UI_MUTED);
  }
}

static void render(window_t *w) {
  system_fill(w, 0, 0, w->client_rect.w, w->client_rect.h, UI_PAPER);
  system_button(w, 16, 13, 94, "Overview");
  system_button(w, 120, 13, 94, "PCI devices");
  system_fill(w, show_pci ? 120 : 16, 42, 94, 2, UI_ACCENT);
  if (show_pci) {
    draw_pci(w);
  } else {
    draw_overview(w);
  }
}

static void handle(window_t *w, event_t *event) {
  int x, y;
  if (!system_click(w, event, &x, &y)) {
    return;
  }
  if (y >= 13 && y < 43) {
    if (x >= 16 && x < 110) {
      show_pci = false;
    } else if (x >= 120 && x < 214) {
      show_pci = true;
    }
  } else if (show_pci && y >= 367 && y < 397) {
    if (x >= 16 && x < 101 && offset) {
      offset -= PCI_ROWS;
    } else if (x >= 111 && x < 179 && offset + PCI_ROWS < count) {
      offset += PCI_ROWS;
    }
  }
  wm_damage_app_clients(&hardware);
}

static void open(void) {
  if (!window) {
    show_pci = false;
    offset = 0;
    count = 0;
    read_cpu();
    truncated = pci_walk(add_device, NULL) != 0;
    serial_print("[HARDWARE] PCI functions found: ");
    serial_print_dec(count);
    serial_print("\n");
  }
  system_open(&hardware, &window, 600, 450);
}

static void close(window_t *w) { window = NULL; kfree(w); }

static app_t hardware = {.name = "Hardware Info", .icon = &icon_system, .open = open,
                         .render = render, .handle_event = handle, .close = close};

void hardware_info_register(void) { app_register(&hardware); }
