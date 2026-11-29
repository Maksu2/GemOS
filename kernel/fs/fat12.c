/*
 * FAT12 reader for floppies (kernel/fs/fat12.h). Layout from the BIOS
 * parameter block in sector 0: reserved sectors, the FAT copies, the root
 * directory, then the data clusters (the first is cluster 2).
 */

#include "fat12.h"

#include "../../drivers/floppy.h"
#include "../include/heap.h"
#include <stddef.h>
#include <string.h>

#define DIR_ENTRY_SIZE 32U
#define ATTR_VOLUME 0x08U
#define ATTR_DIRECTORY 0x10U
#define ATTR_LONG_NAME 0x0FU
#define CLUSTER_END 0xFF8U

static uint8_t *fat;      /* first FAT copy */
static uint8_t *root;     /* root directory */
static uint32_t root_entries;
static uint32_t cluster_sectors;
static uint32_t data_start; /* first sector of cluster 2 */
static uint32_t cluster_count;
static uint8_t sector[FLOPPY_SECTOR_SIZE];

static uint16_t read_u16(const uint8_t *p) {
  return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t read_u32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

void fat12_unmount(void) {
  if (fat != NULL) {
    kfree(fat);
    fat = NULL;
  }
  if (root != NULL) {
    kfree(root);
    root = NULL;
  }
}

int fat12_mount(void) {
  uint32_t reserved;
  uint32_t fat_copies;
  uint32_t fat_sectors;
  uint32_t total;
  uint32_t root_sectors;
  int result;

  fat12_unmount();
  result = floppy_read(0, 1, sector);
  if (result != FLOPPY_OK) {
    return result;
  }
  reserved = read_u16(sector + 14);
  fat_copies = sector[16];
  root_entries = read_u16(sector + 17);
  total = read_u16(sector + 19);
  fat_sectors = read_u16(sector + 22);
  cluster_sectors = sector[13];
  if (read_u16(sector + 11) != FLOPPY_SECTOR_SIZE || sector[510] != 0x55U ||
      sector[511] != 0xAAU || reserved == 0U || fat_copies == 0U ||
      fat_sectors == 0U || fat_sectors > 12U || cluster_sectors == 0U ||
      root_entries == 0U || root_entries > 512U ||
      root_entries % (FLOPPY_SECTOR_SIZE / DIR_ENTRY_SIZE) != 0U ||
      total == 0U || total > FLOPPY_SECTORS) {
    return FAT12_ERR_FORMAT;
  }
  root_sectors = root_entries * DIR_ENTRY_SIZE / FLOPPY_SECTOR_SIZE;
  data_start = reserved + fat_copies * fat_sectors + root_sectors;
  if (data_start >= total) {
    return FAT12_ERR_FORMAT;
  }
  cluster_count = (total - data_start) / cluster_sectors;
  if (cluster_count >= 4085U || /* more clusters: FAT16 */
      fat_sectors * FLOPPY_SECTOR_SIZE < (cluster_count + 2U) * 3U / 2U + 2U) {
    return FAT12_ERR_FORMAT;
  }

  fat = (uint8_t *)kalloc(fat_sectors * FLOPPY_SECTOR_SIZE);
  root = (uint8_t *)kalloc(root_sectors * FLOPPY_SECTOR_SIZE);
  if (fat == NULL || root == NULL) {
    fat12_unmount();
    return FAT12_ERR_NOMEM;
  }
  result = floppy_read(reserved, fat_sectors, fat);
  if (result == FLOPPY_OK) {
    result = floppy_read(reserved + fat_copies * fat_sectors, root_sectors,
                         root);
  }
  if (result != FLOPPY_OK) {
    fat12_unmount();
  }
  return result;
}

static uint32_t fat_next(uint32_t cluster) {
  uint32_t offset = cluster + cluster / 2U;
  uint32_t value = read_u16(fat + offset);

  return (cluster & 1U) ? value >> 4 : value & 0xFFFU;
}

/* Directory entry -> file; 0 for entries that are not plain files. */
static int entry_file(const uint8_t *entry, fat12_file_t *file) {
  uint32_t length = 0;

  if (entry[0] == 0xE5U || (entry[11] & ATTR_LONG_NAME) == ATTR_LONG_NAME ||
      (entry[11] & (ATTR_VOLUME | ATTR_DIRECTORY)) != 0U) {
    return 0;
  }
  for (int i = 0; i < 8 && entry[i] != ' '; ++i) {
    file->name[length++] = (char)entry[i];
  }
  if (entry[8] != ' ') {
    file->name[length++] = '.';
    for (int i = 8; i < 11 && entry[i] != ' '; ++i) {
      file->name[length++] = (char)entry[i];
    }
  }
  file->name[length] = '\0';
  file->cluster = read_u16(entry + 26);
  file->size = read_u32(entry + 28);
  return length != 0U;
}

int fat12_list(fat12_list_fn_t fn, void *ctx) {
  if (root == NULL) {
    return FAT12_ERR_FORMAT;
  }
  for (uint32_t i = 0; i < root_entries; ++i) {
    const uint8_t *entry = root + i * DIR_ENTRY_SIZE;
    fat12_file_t file;

    if (entry[0] == 0U) {
      break; /* no more entries */
    }
    if (entry_file(entry, &file)) {
      fn(ctx, &file);
    }
  }
  return FAT12_OK;
}

static int same_name(const char *a, const char *b) {
  for (; *a != '\0' && *b != '\0'; ++a, ++b) {
    char x = (*a >= 'a' && *a <= 'z') ? (char)(*a - 32) : *a;
    char y = (*b >= 'a' && *b <= 'z') ? (char)(*b - 32) : *b;
    if (x != y) {
      return 0;
    }
  }
  return *a == *b;
}

int fat12_find(const char *name, fat12_file_t *file) {
  if (root == NULL) {
    return FAT12_ERR_FORMAT;
  }
  for (uint32_t i = 0; i < root_entries; ++i) {
    const uint8_t *entry = root + i * DIR_ENTRY_SIZE;

    if (entry[0] == 0U) {
      break;
    }
    if (entry_file(entry, file) && same_name(file->name, name)) {
      return FAT12_OK;
    }
  }
  return FAT12_ERR_NOENT;
}

int fat12_read(const fat12_file_t *file, void *buf, uint32_t len) {
  uint32_t cluster_bytes = cluster_sectors * FLOPPY_SECTOR_SIZE;
  uint32_t cluster = file->cluster;
  uint32_t done = 0;
  uint32_t steps = 0;
  uint8_t *out = (uint8_t *)buf;

  if (len > file->size) {
    len = file->size;
  }
  while (done < len) {
    uint32_t take = len - done;
    int result;

    if (cluster < 2U || cluster >= cluster_count + 2U ||
        ++steps > cluster_count) {
      return FAT12_ERR_CORRUPT;
    }
    if (take >= cluster_bytes) {
      take = cluster_bytes;
      result = floppy_read(data_start + (cluster - 2U) * cluster_sectors,
                           cluster_sectors, out + done);
    } else {
      /* the end of what was asked: whole sectors through `sector` */
      uint32_t lba = data_start + (cluster - 2U) * cluster_sectors;
      uint32_t copied = 0;

      result = FLOPPY_OK;
      while (result == FLOPPY_OK && copied < take) {
        uint32_t part = take - copied;

        if (part > FLOPPY_SECTOR_SIZE) {
          part = FLOPPY_SECTOR_SIZE;
        }
        result = floppy_read(lba++, 1, sector);
        memcpy(out + done + copied, sector, part);
        copied += part;
      }
    }
    if (result != FLOPPY_OK) {
      return result;
    }
    done += take;
    if (done < len) {
      cluster = fat_next(cluster);
      if (cluster >= CLUSTER_END) {
        return FAT12_ERR_CORRUPT; /* the chain ends before the file */
      }
    }
  }
  return (int)done;
}
