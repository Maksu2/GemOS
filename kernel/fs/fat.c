/*
 * FAT12/16/32 reader (kernel/fs/fat.h). The boot sector's BIOS parameter
 * block gives the layout: reserved sectors, the FAT copies, the root
 * directory (FAT12/16: a fixed area; FAT32: a cluster chain from the root
 * cluster), then the data clusters, the first of which is cluster 2. The
 * kind follows from the number of clusters, as Microsoft's specification
 * says: below 4085 FAT12, below 65525 FAT16, else FAT32.
 */

#include "fat.h"

#include "../include/heap.h"
#include <stddef.h>
#include <string.h>

#define SECTOR 512U
#define ROOT_MAX_BYTES (64U * 1024U)
#define ATTR_HIDDEN 0x02U
#define ATTR_VOLUME 0x08U
#define ATTR_DIRECTORY 0x10U
#define ATTR_LONG_NAME 0x0FU

enum { FAT12 = 12, FAT16 = 16, FAT32 = 32 };

static fat_read_fn_t read_sectors;
static int kind;
static uint32_t fat_start;       /* first sector of the first FAT */
static uint32_t data_start;      /* first sector of cluster 2 */
static uint32_t cluster_sectors;
static uint32_t cluster_count;
static uint8_t *root;
static uint32_t root_bytes;
static uint8_t sector[SECTOR];
static uint8_t fat_cache[2 * SECTOR]; /* a FAT12 entry may cross sectors */
static uint32_t fat_cached = 0xFFFFFFFFU;

static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static uint32_t u32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static int is_power_of_two(uint32_t value) {
  return value != 0U && (value & (value - 1U)) == 0U;
}

/* A boot sector with a BIOS parameter block GemOS can read. */
static int boot_sector_ok(const uint8_t *s) {
  return s[510] == 0x55U && s[511] == 0xAAU && u16(s + 11) == SECTOR &&
         is_power_of_two(s[13]) && u16(s + 14) != 0U &&
         (s[16] == 1U || s[16] == 2U) &&
         (u16(s + 19) != 0U || u32(s + 32) != 0U) &&
         (u16(s + 22) != 0U || u32(s + 36) != 0U);
}

static uint32_t next_cluster(uint32_t cluster, int *result) {
  uint32_t offset = kind == FAT12   ? cluster + cluster / 2U
                    : kind == FAT16 ? cluster * 2U
                                    : cluster * 4U;
  uint32_t lba = fat_start + offset / SECTOR;
  uint32_t at = offset % SECTOR;
  uint32_t value;

  if (lba != fat_cached) {
    *result = read_sectors(lba, 2, fat_cache);
    if (*result != FAT_OK) {
      fat_cached = 0xFFFFFFFFU;
      return 0;
    }
    fat_cached = lba;
  }
  if (kind == FAT12) {
    value = u16(fat_cache + at);
    value = (cluster & 1U) ? value >> 4 : value & 0xFFFU;
    return value >= 0xFF8U ? 0xFFFFFFFFU : value;
  }
  if (kind == FAT16) {
    value = u16(fat_cache + at);
    return value >= 0xFFF8U ? 0xFFFFFFFFU : value;
  }
  value = u32(fat_cache + at) & 0x0FFFFFFFU;
  return value >= 0x0FFFFFF8U ? 0xFFFFFFFFU : value;
}

static int cluster_ok(uint32_t cluster) {
  return cluster >= 2U && cluster < cluster_count + 2U;
}

/* Up to len bytes of a cluster chain into out. */
static int read_chain(uint32_t cluster, uint8_t *out, uint32_t len) {
  uint32_t cluster_bytes = cluster_sectors * SECTOR;
  uint32_t done = 0;
  uint32_t steps = 0;
  uint32_t limit = len / cluster_bytes + 2U;
  int result = FAT_OK;

  while (done < len) {
    uint32_t lba;
    uint32_t part = len - done < cluster_bytes ? len - done : cluster_bytes;
    uint32_t whole = part / SECTOR;

    if (!cluster_ok(cluster) || ++steps > limit) {
      return FAT_ERR_CORRUPT;
    }
    lba = data_start + (cluster - 2U) * cluster_sectors;
    if (whole > 0U) {
      result = read_sectors(lba, whole, out + done);
      if (result != FAT_OK) {
        return result;
      }
    }
    if (part % SECTOR) {
      result = read_sectors(lba + whole, 1, sector);
      if (result != FAT_OK) {
        return result;
      }
      memcpy(out + done + whole * SECTOR, sector, part % SECTOR);
    }
    done += part;
    if (done < len) {
      cluster = next_cluster(cluster, &result);
      if (result != FAT_OK) {
        return result;
      }
    }
  }
  return (int)done;
}

void fat_unmount(void) {
  if (root != NULL) {
    kfree(root);
    root = NULL;
  }
  read_sectors = NULL;
  kind = 0;
  fat_cached = 0xFFFFFFFFU;
}

int fat_mount(fat_read_fn_t read, uint32_t disk_sectors) {
  uint32_t start = 0;
  uint32_t total;
  uint32_t fat_sectors;
  uint32_t root_entries;
  uint32_t root_sectors;
  int result;

  fat_unmount();
  read_sectors = read;
  result = read(0, 1, sector);
  if (result != FAT_OK) {
    return result;
  }
  if (!boot_sector_ok(sector)) {
    /* an MBR: the first FAT partition */
    if (sector[510] != 0x55U || sector[511] != 0xAAU) {
      return FAT_ERR_FORMAT;
    }
    for (int i = 0; i < 4 && start == 0U; ++i) {
      const uint8_t *entry = sector + 446 + i * 16;

      switch (entry[4]) {
      case 0x01: case 0x04: case 0x06: case 0x0E: case 0x0B: case 0x0C:
        start = u32(entry + 8);
        break;
      default:
        break;
      }
    }
    if (start == 0U || start >= disk_sectors) {
      return FAT_ERR_FORMAT;
    }
    result = read(start, 1, sector);
    if (result != FAT_OK) {
      return result;
    }
    if (!boot_sector_ok(sector)) {
      return FAT_ERR_FORMAT;
    }
  }

  cluster_sectors = sector[13];
  total = u16(sector + 19) ? u16(sector + 19) : u32(sector + 32);
  fat_sectors = u16(sector + 22) ? u16(sector + 22) : u32(sector + 36);
  root_entries = u16(sector + 17);
  root_sectors = (root_entries * 32U + SECTOR - 1U) / SECTOR;
  fat_start = start + u16(sector + 14);
  data_start = fat_start + sector[16] * fat_sectors + root_sectors;
  if (data_start >= start + total || start + total > disk_sectors) {
    return FAT_ERR_FORMAT;
  }
  cluster_count = (start + total - data_start) / cluster_sectors;
  kind = cluster_count < 4085U ? FAT12 : cluster_count < 65525U ? FAT16 : FAT32;

  if (kind != FAT32) {
    root_bytes = root_sectors * SECTOR;
    if (root_bytes == 0U || root_bytes > ROOT_MAX_BYTES) {
      return FAT_ERR_FORMAT;
    }
    root = (uint8_t *)kalloc(root_bytes);
    if (root == NULL) {
      return FAT_ERR_NOMEM;
    }
    result = read(data_start - root_sectors, root_sectors, root);
  } else {
    uint32_t cluster = u32(sector + 44);
    uint32_t cluster_bytes = cluster_sectors * SECTOR;

    /* as many clusters of the root directory as fit in 64 KB */
    root_bytes = cluster_bytes;
    root = (uint8_t *)kalloc(ROOT_MAX_BYTES);
    if (root == NULL) {
      return FAT_ERR_NOMEM;
    }
    result = FAT_OK;
    for (uint32_t at = 0; at + cluster_bytes <= ROOT_MAX_BYTES;
         at += cluster_bytes) {
      result = read_chain(cluster, root + at, cluster_bytes);
      if (result < 0) {
        break;
      }
      root_bytes = at + cluster_bytes;
      result = FAT_OK;
      cluster = next_cluster(cluster, &result);
      if (result != FAT_OK || !cluster_ok(cluster)) {
        break; /* the end of the directory */
      }
    }
  }
  if (result < 0) {
    fat_unmount();
    return result;
  }
  return FAT_OK;
}

const char *fat_kind(void) {
  return kind == FAT12 ? "FAT12" : kind == FAT16 ? "FAT16" : kind == FAT32 ? "FAT32" : "";
}

/* "NAME.EXT" from a directory entry; 0 for a name GemOS cannot show */
static int short_name(const uint8_t *entry, char *name) {
  int length = 0;

  for (int i = 0; i < 8 && entry[i] != ' '; ++i) {
    name[length++] = (char)entry[i];
  }
  if (entry[8] != ' ') {
    name[length++] = '.';
    for (int i = 8; i < 11 && entry[i] != ' '; ++i) {
      name[length++] = (char)entry[i];
    }
  }
  name[length] = '\0';
  for (int i = 0; i < length; ++i) {
    if (name[i] < 0x21 || name[i] > 0x7E) {
      return 0;
    }
  }
  return length > 0;
}

static int walk(fat_list_fn_t fn, void *ctx, const char *wanted,
                fat_file_t *found) {
  int mac_companion = 0; /* the long name of the next entry is "._..." */

  if (root == NULL) {
    return FAT_ERR_FORMAT;
  }
  for (uint32_t at = 0; at + 32U <= root_bytes; at += 32U) {
    const uint8_t *entry = root + at;
    uint8_t attr = entry[11];
    fat_file_t file;

    if (entry[0] == 0x00U) {
      break; /* the end of the directory */
    }
    if (entry[0] == 0xE5U) {
      mac_companion = 0;
      continue; /* deleted */
    }
    if ((attr & 0x3FU) == ATTR_LONG_NAME) {
      if ((entry[0] & 0x1FU) == 1U) { /* the first 13 characters */
        mac_companion = entry[1] == '.' && entry[3] == '_';
      }
      continue;
    }
    if (mac_companion || (attr & (ATTR_HIDDEN | ATTR_VOLUME | ATTR_DIRECTORY)) ||
        !short_name(entry, file.name)) {
      mac_companion = 0;
      continue;
    }
    mac_companion = 0;
    file.size = u32(entry + 28);
    file.cluster = ((uint32_t)u16(entry + 20) << 16) | u16(entry + 26);
    if (kind != FAT32) {
      file.cluster &= 0xFFFFU;
    }
    if (fn != NULL) {
      fn(ctx, &file);
    } else {
      int i = 0;

      while (file.name[i] != '\0' && wanted[i] != '\0' &&
             (file.name[i] | 0x20) == (wanted[i] | 0x20)) {
        ++i;
      }
      if (file.name[i] == '\0' && wanted[i] == '\0') {
        *found = file;
        return FAT_OK;
      }
    }
  }
  return fn != NULL ? FAT_OK : FAT_ERR_NOENT;
}

int fat_list(fat_list_fn_t fn, void *ctx) { return walk(fn, ctx, NULL, NULL); }

int fat_find(const char *name, fat_file_t *file) {
  return walk(NULL, NULL, name, file);
}

int fat_read(const fat_file_t *file, void *buf, uint32_t len) {
  if (root == NULL) {
    return FAT_ERR_FORMAT;
  }
  if (len > file->size) {
    len = file->size;
  }
  if (len == 0U) {
    return 0;
  }
  return read_chain(file->cluster, (uint8_t *)buf, len);
}
