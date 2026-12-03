#include "fat.h"
#include <stddef.h>
#include <string.h>

#define SECTOR 512U
#define SECTOR_ENTRIES (SECTOR / 32U)
#define ATTR_HIDDEN 0x02U
#define ATTR_VOLUME 0x08U
#define ATTR_DIRECTORY 0x10U
#define ATTR_LONG_NAME 0x0FU

enum { FAT12 = 12, FAT16 = 16, FAT32 = 32 };

static fat_read_fn_t read_sectors;
static uint32_t fat_start, fat_length, data_start, cluster_sectors, cluster_count;
static uint32_t root_start, root_entries, root_cluster, identity;
static int kind;
static uint8_t sector[SECTOR];
static uint32_t sector_cached;
static uint8_t fat_cache[2 * SECTOR];
static uint32_t fat_cached;

static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t u32(const uint8_t *p) {
  return (uint32_t)u16(p) | (uint32_t)u16(p + 2) << 16;
}

static uint32_t hash_bytes(uint32_t hash, const uint8_t *p, uint32_t n) {
  for (uint32_t i = 0; i < n; ++i) hash = (hash ^ p[i]) * 16777619U;
  return hash;
}

static int boot_sector_ok(const uint8_t *s) {
  return s[510] == 0x55 && s[511] == 0xaa && u16(s + 11) == SECTOR &&
         s[13] && !(s[13] & (s[13] - 1U)) && s[13] <= 128 &&
         u16(s + 14) && (s[16] == 1 || s[16] == 2) &&
         (u16(s + 19) || u32(s + 32)) && (u16(s + 22) || u32(s + 36));
}

static int cluster_ok(uint32_t cluster) {
  return cluster >= 2 && cluster - 2 < cluster_count &&
         (kind == FAT12 ? cluster < 0xff0U :
          kind == FAT16 ? cluster < 0xfff0U : cluster < 0x0ffffff0U);
}

static uint32_t cluster_lba(uint32_t cluster) {
  return data_start + (cluster - 2U) * cluster_sectors;
}

static int get_sector(uint32_t lba) {
  if (lba == sector_cached) return FAT_OK;
  int result = read_sectors(lba, 1, sector);
  sector_cached = result == FAT_OK ? lba : UINT32_MAX;
  return result;
}

void fat_unmount(void) {
  read_sectors = NULL;
  sector_cached = fat_cached = UINT32_MAX;
  kind = 0;
}

int fat_mount(fat_read_fn_t read, uint32_t disk_sectors) {
  fat_unmount();
  if (!read || !disk_sectors) return FAT_ERR_FORMAT;
  read_sectors = read;
  uint32_t start = 0, limit = disk_sectors;
  int status = get_sector(0);
  if (status != FAT_OK) return status;
  if (!boot_sector_ok(sector)) {
    if (sector[510] != 0x55 || sector[511] != 0xaa) return FAT_ERR_FORMAT;
    for (int i = 0; i < 4; ++i) {
      const uint8_t *part = sector + 446 + i * 16;
      switch (part[4]) {
      case 0x01: case 0x04: case 0x06: case 0x0e: case 0x0b: case 0x0c:
        start = u32(part + 8);
        limit = u32(part + 12);
        break;
      }
      if (start) break;
    }
    if (!start || start >= disk_sectors || !limit || limit > disk_sectors - start)
      return FAT_ERR_FORMAT;
    status = get_sector(start);
    if (status != FAT_OK) return status;
    if (!boot_sector_ok(sector)) return FAT_ERR_FORMAT;
  }

  uint32_t total = u16(sector + 19) ? u16(sector + 19) : u32(sector + 32);
  uint32_t first_fat = u16(sector + 14);
  fat_length = u16(sector + 22) ? u16(sector + 22) : u32(sector + 36);
  root_entries = u16(sector + 17);
  uint32_t fixed_sectors = (root_entries + SECTOR_ENTRIES - 1U) / SECTOR_ENTRIES;
  uint64_t fixed_start = (uint64_t)first_fat + (uint64_t)sector[16] * fat_length;
  uint64_t first_data = fixed_start + fixed_sectors;
  if (total > limit || first_data >= total) return FAT_ERR_FORMAT;
  cluster_sectors = sector[13];
  cluster_count = (total - (uint32_t)first_data) / cluster_sectors;
  if (!cluster_count || cluster_count > 0x0fffffeeU) return FAT_ERR_FORMAT;
  int format = cluster_count < 4085U ? FAT12 : cluster_count < 65525U ? FAT16 : FAT32;
  uint32_t max_entry = cluster_count + 1U;
  uint32_t bytes = format == FAT12 ? max_entry + max_entry / 2U + 2U :
                   format == FAT16 ? 2U * max_entry + 2U : 4U * max_entry + 4U;
  if ((bytes + SECTOR - 1U) / SECTOR > fat_length) return FAT_ERR_FORMAT;

  root_cluster = 0;
  if (format == FAT32) {
    if (root_entries || u16(sector + 22) || u16(sector + 42)) return FAT_ERR_FORMAT;
    uint16_t flags = u16(sector + 40);
    if (flags & 0x80U) {
      uint32_t active = flags & 0x0f;
      if (active >= sector[16]) return FAT_ERR_FORMAT;
      first_fat += active * fat_length;
    }
    root_cluster = u32(sector + 44);
    if (root_cluster < 2 || root_cluster - 2 >= cluster_count ||
        root_cluster >= 0x0ffffff0U) return FAT_ERR_FORMAT;
  } else if (!root_entries || !u16(sector + 22)) {
    return FAT_ERR_FORMAT;
  }
  fat_start = start + first_fat;
  root_start = start + (uint32_t)fixed_start;
  data_start = start + (uint32_t)first_data;
  uint32_t hash = hash_bytes(2166136261U ^ disk_sectors ^ start, sector, SECTOR);
  status = get_sector(format == FAT32 ? cluster_lba(root_cluster) : root_start);
  if (status != FAT_OK) return status;
  hash = hash_bytes(hash, sector, SECTOR);
  identity = hash ? hash : 1;
  kind = format;
  return FAT_OK;
}

const char *fat_kind(void) {
  return kind == FAT12 ? "FAT12" : kind == FAT16 ? "FAT16" : kind == FAT32 ? "FAT32" : "";
}
uint32_t fat_identity(void) { return identity; }

static int next_cluster(uint32_t cluster, uint32_t *next) {
  uint32_t offset = kind == FAT12 ? cluster + cluster / 2U :
                    kind == FAT16 ? cluster * 2U : cluster * 4U;
  uint32_t relative = offset / SECTOR, at = offset % SECTOR;
  if (relative >= fat_length) return FAT_ERR_CORRUPT;
  uint32_t lba = fat_start + relative;
  if (lba != fat_cached) {
    uint32_t count = kind == FAT12 && relative + 1 < fat_length ? 2 : 1;
    int status = read_sectors(lba, count, fat_cache);
    if (status != FAT_OK) { fat_cached = UINT32_MAX; return status; }
    fat_cached = lba;
  }
  if (kind == FAT12 && at == SECTOR - 1 && relative + 1 == fat_length)
    return FAT_ERR_CORRUPT;
  uint32_t value = kind == FAT32 ? u32(fat_cache + at) & 0x0fffffffU :
                                   u16(fat_cache + at);
  if (kind == FAT12) value = cluster & 1U ? value >> 4 : value & 0xfffU;
  if (value >= (kind == FAT12 ? 0xff8U : kind == FAT16 ? 0xfff8U : 0x0ffffff8U))
    return FAT_END;
  if (!cluster_ok(value)) return FAT_ERR_CORRUPT;
  *next = value;
  return FAT_OK;
}

static fat_chain_t chain_start(uint32_t cluster) {
  return (fat_chain_t){cluster, cluster, 0, 1};
}

/* Brent cycle detection uses constant space. Directory walks have no size
 * in their entry, so a bad chain must terminate without revisiting forever. */
static int chain_step(fat_chain_t *chain) {
  uint32_t next;
  int status = next_cluster(chain->cluster, &next);
  if (status != FAT_OK) return status;
  if (next == chain->anchor) return FAT_ERR_CORRUPT;
  chain->cluster = next;
  if (++chain->span == chain->power) {
    chain->anchor = next;
    chain->power *= 2;
    chain->span = 0;
  }
  return FAT_OK;
}

int fat_dir_open(uint32_t directory, fat_directory_t *iter) {
  if (!kind) return FAT_ERR_FORMAT;
  memset(iter, 0, sizeof(*iter));
  iter->fixed = !directory && kind != FAT32;
  if (iter->fixed) {
    iter->fixed_left = root_entries;
  } else {
    uint32_t cluster = directory ? directory : root_cluster;
    if (!cluster_ok(cluster)) return FAT_ERR_CORRUPT;
    iter->chain = chain_start(cluster);
  }
  return FAT_OK;
}

static int dir_record(fat_directory_t *iter, const uint8_t **out) {
  if (iter->slot == UINT32_MAX) return FAT_ERR_CORRUPT;
  if (iter->fixed && !iter->fixed_left) return FAT_END;
  if (!iter->fixed && iter->sector_at == cluster_sectors) {
    int status = chain_step(&iter->chain);
    if (status != FAT_OK) return status;
    iter->sector_at = 0;
  }
  uint32_t lba = (iter->fixed ? root_start : cluster_lba(iter->chain.cluster)) +
                 iter->sector_at;
  int status = get_sector(lba);
  if (status != FAT_OK) return status;
  *out = sector + (iter->slot % SECTOR_ENTRIES) * 32U;
  if (iter->fixed) --iter->fixed_left;
  if (++iter->slot % SECTOR_ENTRIES == 0) ++iter->sector_at;
  return FAT_OK;
}

static int short_name(const uint8_t *entry, char *name) {
  uint32_t n = 0;
  for (uint32_t i = 0; i < 8 && entry[i] != ' '; ++i)
    name[n++] = (char)entry[i];
  if (entry[8] != ' ') {
    name[n++] = '.';
    for (uint32_t i = 8; i < 11 && entry[i] != ' '; ++i)
      name[n++] = (char)entry[i];
  }
  name[n] = 0;
  for (uint32_t i = 0; i < n; ++i)
    if (name[i] < 0x21 || name[i] > 0x7e || name[i] == '/' || name[i] == '\\')
      return 0;
  return n != 0 && strcmp(name, ".") != 0 && strcmp(name, "..") != 0;
}

static void long_record(fat_directory_t *iter, const uint8_t *e) {
  static const uint8_t at[] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
  uint8_t seq = e[0] & 31U;
  if ((e[0] & 0xa0U) || seq == 0 || seq > 20 || e[12] || u16(e + 26)) {
    iter->lfn_total = 0;
    return;
  }
  if (e[0] & 0x40U) {
    iter->lfn_total = iter->lfn_next = seq;
    iter->lfn_checksum = e[13];
  }
  if (seq != iter->lfn_next || e[13] != iter->lfn_checksum) {
    iter->lfn_total = 0;
    return;
  }
  for (uint32_t i = 0; i < sizeof(at); ++i)
    iter->chars[(seq - 1U) * 13U + i] = u16(e + at[i]);
  --iter->lfn_next;
}

static char transliterate(uint16_t c) {
  switch (c) {
  case 0x104: return 'A'; case 0x105: return 'a';
  case 0x106: return 'C'; case 0x107: return 'c';
  case 0x118: return 'E'; case 0x119: return 'e';
  case 0x141: return 'L'; case 0x142: return 'l';
  case 0x143: return 'N'; case 0x144: return 'n';
  case 0xd3:  return 'O'; case 0xf3:  return 'o';
  case 0x15a: return 'S'; case 0x15b: return 's';
  case 0x179: case 0x17b: return 'Z';
  case 0x17a: case 0x17c: return 'z';
  default:
    return c >= 32 && c < 127 && c != '/' && c != '\\' ? (char)c : '_';
  }
}

static int long_name(const fat_directory_t *iter, const uint8_t *short_entry,
                     char *out) {
  if (!iter->lfn_total || iter->lfn_next) return 0;
  uint8_t sum = 0;
  for (uint32_t i = 0; i < 11; ++i)
    sum = (uint8_t)((sum >> 1 | (sum & 1U) << 7) + short_entry[i]);
  if (sum != iter->lfn_checksum) return 0;

  uint32_t n = 0, length = iter->lfn_total * 13U;
  int ended = 0;
  for (uint32_t i = 0; i < length; ++i) {
    uint16_t c = iter->chars[i];
    if (ended) {
      if (c != 0xffffU) return 0;
    } else if (c == 0) {
      ended = 1;
    } else if (c == 0xffffU || i >= FAT_LONG_MAX) {
      return 0;
    } else if (c < 0x300 || c > 0x36f) {
      out[n++] = transliterate(c); /* omit combining accents */
    }
  }
  out[n] = 0;
  return n != 0 && strcmp(out, ".") != 0 && strcmp(out, "..") != 0;
}

int fat_dir_next(fat_directory_t *iter, fat_entry_t *out) {
  for (;;) {
    const uint8_t *record;
    int status = dir_record(iter, &record);
    if (status != FAT_OK) return status;
    if (record[0] == 0) return FAT_END;
    uint8_t attr = record[11];
    if (record[0] != 0xe5 && attr == ATTR_LONG_NAME) {
      long_record(iter, record);
      continue;
    }
    int lfn = long_name(iter, record, out->name);
    iter->lfn_total = 0;
    if (record[0] == 0xe5 || record[0] == '.' ||
        (attr & (ATTR_HIDDEN | ATTR_VOLUME))) continue;
    if (!short_name(record, out->file.name)) {
      if (!lfn) continue;
      out->file.name[0] = 0;
    }
    if (!lfn) strcpy(out->name, out->file.name);
    if (out->name[0] == '.' && out->name[1] == '_') continue;
    out->slot = iter->slot - 1;
    out->directory = (attr & ATTR_DIRECTORY) != 0;
    out->file.size = u32(record + 28);
    out->file.cluster = u16(record + 26);
    if (kind == FAT32) out->file.cluster |= (uint32_t)u16(record + 20) << 16;
    return FAT_OK;
  }
}

void fat_stream_open(const fat_file_t *file, fat_stream_t *stream) {
  *stream = (fat_stream_t){chain_start(file->cluster), 0, 0, file->size};
}

int fat_stream_read(fat_stream_t *stream, void *buf, uint32_t len) {
  uint32_t remaining = stream->size - stream->pos;
  if (len > remaining) len = remaining;
  if (len > INT32_MAX) return FAT_ERR_CORRUPT;
  uint32_t cluster_bytes = cluster_sectors * SECTOR, done = 0;
  uint8_t *out = buf;
  while (done < len) {
    if (!cluster_ok(stream->chain.cluster)) return FAT_ERR_CORRUPT;
    if (stream->in_cluster == cluster_bytes) {
      int status = chain_step(&stream->chain);
      if (status != FAT_OK) return status == FAT_END ? FAT_ERR_CORRUPT : status;
      stream->in_cluster = 0;
    }
    uint32_t lba = cluster_lba(stream->chain.cluster) + stream->in_cluster / SECTOR;
    uint32_t at = stream->in_cluster % SECTOR;
    uint32_t part = len - done;
    if (part > cluster_bytes - stream->in_cluster) part = cluster_bytes - stream->in_cluster;
    int status;
    if (!at && part >= SECTOR) {
      uint32_t sectors = part / SECTOR;
      status = read_sectors(lba, sectors, out + done);
      part = sectors * SECTOR;
    } else {
      if (part > SECTOR - at) part = SECTOR - at;
      status = get_sector(lba);
      if (status == FAT_OK) memcpy(out + done, sector + at, part);
    }
    if (status != FAT_OK) return status;
    stream->in_cluster += part;
    stream->pos += part;
    done += part;
  }
  if (done && stream->pos == stream->size) {
    uint32_t next;
    int status = next_cluster(stream->chain.cluster, &next);
    if (status != FAT_END) return status == FAT_OK ? FAT_ERR_CORRUPT : status;
  }
  return (int)done;
}

int fat_list(fat_list_fn_t fn, void *ctx) {
  fat_directory_t iter;
  fat_entry_t entry;
  int status = fat_dir_open(0, &iter);
  if (status != FAT_OK) return status;
  while ((status = fat_dir_next(&iter, &entry)) == FAT_OK)
    if (!entry.directory && entry.file.name[0]) fn(ctx, &entry.file);
  return status == FAT_END ? FAT_OK : status;
}

int fat_find(const char *name, fat_file_t *file) {
  fat_directory_t iter;
  fat_entry_t entry;
  int status = fat_dir_open(0, &iter);
  if (status != FAT_OK) return status;
  while ((status = fat_dir_next(&iter, &entry)) == FAT_OK) {
    if (entry.directory) continue;
    uint32_t i = 0;
    while (name[i] && entry.file.name[i] &&
           (name[i] | 0x20) == (entry.file.name[i] | 0x20)) ++i;
    if (!name[i] && !entry.file.name[i]) { *file = entry.file; return FAT_OK; }
  }
  return status == FAT_END ? FAT_ERR_NOENT : status;
}

int fat_read(const fat_file_t *file, void *buf, uint32_t len) {
  if (!kind) return FAT_ERR_FORMAT;
  fat_stream_t stream;
  fat_stream_open(file, &stream);
  return fat_stream_read(&stream, buf, len);
}
