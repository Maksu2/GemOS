/*
 * ISO 9660 reader (kernel/fs/iso9660.h). The primary volume descriptor is
 * the first one of type 1 from sector 16; its root directory record (at
 * byte 156) gives the root directory's extent and size. Directory records
 * never cross a sector; a zero length byte ends the records of a sector.
 */

#include "iso9660.h"

#include "../../drivers/atapi.h"
#include "../include/heap.h"
#include <stddef.h>
#include <string.h>

#define SECTOR ATAPI_SECTOR_SIZE
#define DESCRIPTORS_START 16U
#define DESCRIPTORS_MAX 16U
#define TYPE_PRIMARY 1U
#define TYPE_TERMINATOR 255U
#define ROOT_RECORD 156U
#define ROOT_MAX_SECTORS 16U /* 32 KB of directory records, ~700 files */
#define FLAG_DIRECTORY 0x02U
#define FLAG_MULTI_EXTENT 0x80U

static uint8_t sector[SECTOR];
static uint8_t *root;
static uint32_t root_sectors;
static int is_open;

static uint32_t read_u32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static int mount(void) {
  uint32_t extent = 0;
  uint32_t size = 0;
  int found = 0;

  for (uint32_t i = 0; i < DESCRIPTORS_MAX && !found; ++i) {
    int result = atapi_read(DESCRIPTORS_START + i, 1, sector);

    if (result != ATAPI_OK) {
      return result == ATAPI_ERR_RANGE ? ISO_ERR_FORMAT : result;
    }
    if (memcmp(sector + 1, "CD001", 5) != 0 ||
        sector[0] == TYPE_TERMINATOR) {
      break;
    }
    if (sector[0] == TYPE_PRIMARY && sector[128] == (SECTOR & 0xFF) &&
        sector[129] == (SECTOR >> 8)) {
      extent = read_u32(sector + ROOT_RECORD + 2);
      size = read_u32(sector + ROOT_RECORD + 10);
      found = 1;
    }
  }
  if (!found || size == 0U) {
    return ISO_ERR_FORMAT;
  }
  root_sectors = (size + SECTOR - 1U) / SECTOR;
  if (root_sectors > ROOT_MAX_SECTORS) {
    root_sectors = ROOT_MAX_SECTORS; /* the files past that are not seen */
  }
  root = (uint8_t *)kalloc(root_sectors * SECTOR);
  if (root == NULL) {
    return ISO_ERR_NOMEM;
  }
  {
    int result = atapi_read(extent, root_sectors, root);

    if (result != ATAPI_OK) {
      kfree(root);
      root = NULL;
      return result == ATAPI_ERR_RANGE ? ISO_ERR_FORMAT : result;
    }
  }
  return ISO_OK;
}

int iso_open(int *drive) {
  int result = ATAPI_ERR_NO_DRIVE;

  if (is_open) {
    return ATAPI_ERR_BUSY;
  }
  for (int d = 0; d < atapi_drive_count(); ++d) {
    result = atapi_begin(d);
    if (result == ATAPI_ERR_BUSY || result == ATAPI_ERR_STOPPED) {
      return result;
    }
    if (result != ATAPI_OK) {
      continue; /* empty, or not readable: the next drive */
    }
    result = mount();
    if (result == ISO_OK) {
      is_open = 1;
      if (drive != NULL) {
        *drive = d;
      }
      return ISO_OK;
    }
    atapi_end();
  }
  return result;
}

void iso_close(void) {
  if (!is_open) {
    return;
  }
  if (root != NULL) {
    kfree(root);
    root = NULL;
  }
  is_open = 0;
  atapi_end();
}

/* The name of a directory record without ";1" and a trailing dot; 0 when
 * it is no file GemOS can name. */
static int record_name(const uint8_t *record, char *name) {
  uint32_t length = record[32];
  const uint8_t *id = record + 33;
  uint32_t used = 0;

  for (uint32_t i = 0; i < length && id[i] != ';'; ++i) {
    if (id[i] < 0x21 || id[i] > 0x7E || used >= ISO_NAME_MAX) {
      return 0;
    }
    name[used++] = (char)id[i];
  }
  if (used > 0 && name[used - 1] == '.') {
    --used;
  }
  name[used] = '\0';
  return used > 0;
}

static int walk(iso_list_fn_t fn, void *ctx, const char *wanted,
                iso_file_t *found) {
  iso_file_t file;

  if (!is_open || root == NULL) {
    return ISO_ERR_FORMAT;
  }
  for (uint32_t s = 0; s < root_sectors; ++s) {
    const uint8_t *base = root + s * SECTOR;
    uint32_t at = 0;

    while (at + 34U <= SECTOR) {
      const uint8_t *record = base + at;
      uint32_t length = record[0];

      if (length == 0U) {
        break; /* the rest of the sector is empty */
      }
      if (length < 34U || at + length > SECTOR ||
          33U + record[32] > length) {
        break; /* a record that makes no sense: skip the sector */
      }
      at += length;
      if ((record[25] & (FLAG_DIRECTORY | FLAG_MULTI_EXTENT)) != 0U ||
          !record_name(record, file.name)) {
        continue; /* also ".": id 0x00, "..": id 0x01 */
      }
      file.lba = read_u32(record + 2);
      file.size = read_u32(record + 10);
      if (fn != NULL) {
        fn(ctx, &file);
      } else {
        uint32_t i = 0;

        while (file.name[i] != '\0' && wanted[i] != '\0' &&
               (file.name[i] | 0x20) == (wanted[i] | 0x20)) {
          ++i;
        }
        if (file.name[i] == '\0' && wanted[i] == '\0') {
          *found = file;
          return ISO_OK;
        }
      }
    }
  }
  return fn != NULL ? ISO_OK : ISO_ERR_NOENT;
}

int iso_list(iso_list_fn_t fn, void *ctx) { return walk(fn, ctx, NULL, NULL); }

int iso_find(const char *name, iso_file_t *file) {
  return walk(NULL, NULL, name, file);
}

int iso_read(const iso_file_t *file, uint32_t offset, void *buf,
             uint32_t len) {
  uint8_t *out = (uint8_t *)buf;
  uint32_t done = 0;

  if (!is_open) {
    return ISO_ERR_FORMAT;
  }
  if (offset >= file->size) {
    return 0;
  }
  if (len > file->size - offset) {
    len = file->size - offset;
  }
  while (done < len) {
    uint32_t at = offset + done;
    uint32_t lba = file->lba + at / SECTOR;
    uint32_t within = at % SECTOR;
    uint32_t left = len - done;
    int result;

    if (within == 0U && left >= SECTOR) {
      uint32_t count = left / SECTOR;

      result = atapi_read(lba, count, out + done);
      if (result != ATAPI_OK) {
        return result;
      }
      done += count * SECTOR;
    } else {
      uint32_t part = SECTOR - within < left ? SECTOR - within : left;

      result = atapi_read(lba, 1, sector);
      if (result != ATAPI_OK) {
        return result;
      }
      memcpy(out + done, sector + within, part);
      done += part;
    }
  }
  return (int)done;
}

const char *iso_error(int error) {
  switch (error) {
  case ISO_ERR_FORMAT: return "no ISO 9660 file system on the CD";
  case ISO_ERR_NOENT: return "no such file on the CD";
  case ISO_ERR_NOMEM: return "no memory";
  default: return atapi_error(error);
  }
}
