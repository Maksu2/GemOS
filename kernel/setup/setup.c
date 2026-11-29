/*
 * The installer (kernel/setup/setup.h, docs/INSTALL.md).
 *
 * The install floppy has the layout of the boot area: stage 1 in sector 0,
 * stage 2 in sectors 1-32 and the kernel from sector 33. Installing copies
 * that to the same sectors of the chosen disk, formats GemFS in a
 * partition from sector 8192 to the end of the disk (at most 4 GB), and
 * writes the boot sector with the partition table last: a disk where the
 * install stopped half way does not look like a GemOS disk.
 */

#include "setup.h"

#include "../../drivers/ata.h"
#include "../../drivers/floppy.h"
#include "../../drivers/power.h"
#include "../../drivers/serial.h"
#include "../app/app_manager.h"
#include "../fs/gemfs.h"
#include "../gfx/icons.h"
#include "../gui/topbar/topbar.h"
#include "../include/boot_info.h"
#include "../include/boot_layout.h"
#include "../include/heap.h"
#include "../process.h"
#include "../scheduler.h"
#include <gemos/syscall_abi.h>
#include <stddef.h>
#include <string.h>

#define SECTOR 512U
#define STAGE2_SECTORS 32U
#define CHUNK_SECTORS 64U
#define GEMFS_MAX_SECTORS ((1U << 20) * 8U) /* 4 GB */

extern uint8_t _binary_setup_image_bin_start[];
extern uint8_t _binary_setup_image_bin_end[];

int setup_mode(void) { return boot_info.boot_drive < 0x80U; }

/* -- GemOS Setup ------------------------------------------------------------- */

static void setup_open(void) {
  const uint8_t *image = _binary_setup_image_bin_start;
  size_t size = (size_t)(_binary_setup_image_bin_end - image);

  (void)process_spawn_user_image("SETUP.ELF", image, size);
}

static void setup_action(void) { app_open("GemOS Setup"); }

void setup_init(void) {
  static app_t setup = {
      .name = "GemOS Setup",
      .icon = &icon_setup,
      .open = setup_open,
  };

  if (!setup_mode()) {
    return;
  }
  app_register(&setup);
  topbar_add_system_item("Install GemOS", setup_action);
  serial_print("[SETUP] Started from a floppy: setup mode, no disk mounted\n");
  setup_open();
}

/* -- disks ------------------------------------------------------------------- */

static uint8_t sector_buf[SECTOR];

static uint32_t disk_contents(int index) {
  int empty = 1;

  if (ata_read(index, 0, 1, sector_buf) != ATA_OK) {
    return GEMOS_DISK_OTHER;
  }
  for (uint32_t i = 0; i < SECTOR; ++i) {
    if (sector_buf[i] != 0U) {
      empty = 0;
      break;
    }
  }
  if (empty) {
    return GEMOS_DISK_EMPTY;
  }
  if (memcmp(sector_buf, "GEMOS-FS", 8) == 0) {
    return GEMOS_DISK_GEMFS;
  }
  if (sector_buf[510] == 0x55U && sector_buf[511] == 0xAAU) {
    for (uint32_t i = 0; i < 4U; ++i) {
      if (sector_buf[MBR_PARTITION_TABLE + i * 16U + 4U] ==
          MBR_PARTITION_TYPE_GEMFS) {
        return GEMOS_DISK_GEMOS;
      }
    }
  }
  return GEMOS_DISK_OTHER;
}

int setup_list_disks(gemos_disk_info_t *out, uint32_t max) {
  uint32_t count = 0;

  for (int index = 0; index < ATA_MAX_DEVICES; ++index) {
    const ata_device_t *dev = ata_get_device(index);
    gemos_disk_info_t *info;

    if (dev == NULL) {
      continue;
    }
    if (count < max) {
      info = &out[count];
      memset(info, 0, sizeof(*info));
      info->index = (uint32_t)index;
      info->sectors = dev->sectors;
      info->contents = disk_contents(index);
      strncpy(info->model, dev->model, sizeof(info->model) - 1U);
    }
    ++count;
  }
  return (int)count;
}

/* -- installing -------------------------------------------------------------- */

/* The boot area from the floppy: stage 1, stage 2 and the kernel, in one
 * block of the heap (*size bytes, whole sectors). */
static int read_floppy(uint8_t **image, uint32_t *size) {
  uint32_t kernel_bytes;
  uint32_t sectors;
  int result = floppy_begin(); /* on an error it has ended by itself */

  *image = NULL;
  if (result == FLOPPY_OK) {
    result = floppy_read(BOOT_KERNEL_LBA, 1, sector_buf);
    if (result != FLOPPY_OK) {
      floppy_end();
    }
  }
  if (result != FLOPPY_OK) {
    serial_print("[SETUP] The install floppy cannot be read: ");
    serial_print(floppy_error(result));
    serial_print("\n");
    return result == FLOPPY_ERR_NO_DRIVE || result == FLOPPY_ERR_NO_DISK
               ? GEMOS_ERR_NO_DISK
               : GEMOS_ERR_IO;
  }
  memcpy(&kernel_bytes, sector_buf + KERNEL_HEADER_SIZE_OFFSET,
         sizeof(kernel_bytes));
  sectors = BOOT_KERNEL_LBA + (kernel_bytes + SECTOR - 1U) / SECTOR;
  if (memcmp(sector_buf + KERNEL_HEADER_MAGIC_OFFSET, "GEMK", 4) != 0 ||
      kernel_bytes == 0U || sectors > FLOPPY_SECTORS ||
      sectors > BOOT_AREA_SECTORS) {
    floppy_end();
    serial_print("[SETUP] The floppy in drive A is not the install floppy\n");
    return GEMOS_ERR_FORMAT;
  }
  *image = (uint8_t *)kalloc(sectors * SECTOR);
  if (*image == NULL) {
    floppy_end();
    return GEMOS_ERR_TOO_BIG;
  }
  result = floppy_read(0, sectors, *image);
  floppy_end();
  if (result != FLOPPY_OK || (*image)[510] != 0x55U || (*image)[511] != 0xAAU) {
    kfree(*image);
    *image = NULL;
    serial_print("[SETUP] The install floppy cannot be read\n");
    return result == FLOPPY_OK ? GEMOS_ERR_FORMAT : GEMOS_ERR_IO;
  }
  *size = sectors * SECTOR;
  return GEMOS_OK;
}

static int write_sectors(int index, uint32_t lba, const uint8_t *data,
                         uint32_t sectors) {
  while (sectors > 0U) {
    uint32_t count = sectors < CHUNK_SECTORS ? sectors : CHUNK_SECTORS;

    if (ata_write(index, lba, count, data) != ATA_OK) {
      return GEMOS_ERR_IO;
    }
    lba += count;
    data += count * SECTOR;
    sectors -= count;
    scheduler_preempt_point();
    if (scheduler_kill_pending()) {
      return GEMOS_ERR_IO;
    }
  }
  return GEMOS_OK;
}

static void print_mb(uint32_t sectors) {
  serial_print_dec(sectors / 2048U);
  serial_print(" MB");
}

int setup_install(uint32_t index) {
  const ata_device_t *dev = ata_get_device((int)index);
  uint8_t *image;
  uint32_t size;
  uint32_t partition;
  uint8_t *entry;
  char version[KERNEL_VERSION_MAX + 1];
  int result;

  if (!setup_mode()) {
    return GEMOS_ERR_DENIED;
  }
  if (index >= ATA_MAX_DEVICES || dev == NULL) {
    return GEMOS_ERR_NOENT;
  }
  if (dev->sectors < GEMOS_DISK_MIN_SECTORS) {
    serial_print("[SETUP] ");
    serial_print(dev->model);
    serial_print(" is too small for GemOS\n");
    return GEMOS_ERR_TOO_BIG;
  }
  result = read_floppy(&image, &size);
  if (result != GEMOS_OK) {
    return result;
  }
  memcpy(version, image + BOOT_KERNEL_LBA * SECTOR + KERNEL_HEADER_VERSION_OFFSET,
         KERNEL_VERSION_MAX);
  version[KERNEL_VERSION_MAX] = '\0';

  partition = dev->sectors - BOOT_AREA_SECTORS;
  if (partition > GEMFS_MAX_SECTORS) {
    partition = GEMFS_MAX_SECTORS;
  }
  partition -= partition % 8U; /* whole 4 KB blocks */

  ata_allow_writes((int)index); /* the disk the person chose */
  serial_print("[SETUP] Installing GemOS ");
  serial_print(version);
  serial_print(" on ");
  serial_print(dev->model);
  serial_print("\n");

  /* stage 2 and the kernel, then GemFS, then the boot sector */
  result = write_sectors((int)index, 1, image + SECTOR, size / SECTOR - 1U);
  if (result == GEMOS_OK) {
    int formatted = gemfs_format((int)index, BOOT_AREA_SECTORS, partition,
                                 "GemOS");
    result = formatted == GEMFS_OK ? GEMOS_OK
             : formatted == GEMFS_ERR_NOSPC ? GEMOS_ERR_TOO_BIG
                                            : GEMOS_ERR_IO;
  }
  if (result == GEMOS_OK) {
    memset(image + MBR_PARTITION_TABLE, 0, 64);
    entry = image + MBR_PARTITION_TABLE;
    entry[0] = 0x80;                     /* active */
    entry[1] = 0xFE; entry[2] = 0xFF; entry[3] = 0xFF; /* CHS: use LBA */
    entry[4] = MBR_PARTITION_TYPE_GEMFS;
    entry[5] = 0xFE; entry[6] = 0xFF; entry[7] = 0xFF;
    memcpy(entry + 8, &(uint32_t){BOOT_AREA_SECTORS}, 4);
    memcpy(entry + 12, &partition, 4);
    image[510] = 0x55;
    image[511] = 0xAA;
    result = write_sectors((int)index, 0, image, 1);
  }
  kfree(image);

  if (result != GEMOS_OK) {
    serial_print("[SETUP] Install failed on ");
    serial_print(dev->model);
    serial_print(": the disk could not be written\n");
    return result;
  }
  serial_print("[SETUP] Installed GemOS ");
  serial_print(version);
  serial_print(" on ");
  serial_print(dev->model);
  serial_print(": ");
  print_mb(dev->sectors);
  serial_print(", GemFS ");
  print_mb(partition);
  serial_print("\n");
  return GEMOS_OK;
}

int setup_restart(void) {
  if (!setup_mode()) {
    return GEMOS_ERR_DENIED; /* a running system shuts down from its menu */
  }
  power_restart();
}
