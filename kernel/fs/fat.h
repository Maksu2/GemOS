#ifndef FAT_H
#define FAT_H

#include <stdint.h>

/* Read-only FAT12/16/32 on a disk with 512-byte sectors. The owner keeps the
 * disk open exclusively from fat_mount to fat_unmount. */
#define FAT_NAME_MAX 12
#define FAT_LONG_MAX 255 /* UTF-16 code units */
#define FAT_LONG_BYTES (FAT_LONG_MAX * 3U + 1U)
#define FAT_END 1

enum {
  FAT_OK = 0,
  FAT_ERR_FORMAT = -70,
  FAT_ERR_NOENT = -71,
  FAT_ERR_CORRUPT = -72,
  FAT_ERR_NOMEM = -73,
};

typedef int (*fat_read_fn_t)(uint32_t lba, uint32_t count, void *buf);

typedef struct {
  char name[FAT_NAME_MAX + 1];
  uint32_t size;
  uint32_t cluster;
} fat_file_t;

typedef struct {
  fat_file_t file;
  char name[FAT_LONG_BYTES]; /* validated UTF-8 */
  uint32_t slot;
  int directory;
} fat_entry_t;

typedef struct { uint32_t cluster, anchor, span, power; } fat_chain_t;

typedef struct {
  fat_chain_t chain;
  uint32_t slot, sector_at, fixed_left;
  uint16_t chars[260];
  uint8_t lfn_next, lfn_total, lfn_checksum;
  int fixed;
} fat_directory_t;

typedef struct {
  fat_chain_t chain;
  uint32_t pos, in_cluster, size;
} fat_stream_t;

int fat_mount(fat_read_fn_t read, uint32_t disk_sectors);
void fat_unmount(void);
const char *fat_kind(void);
uint32_t fat_identity(void);

int fat_dir_open(uint32_t directory, fat_directory_t *iter);
int fat_dir_next(fat_directory_t *iter, fat_entry_t *entry);
void fat_stream_open(const fat_file_t *file, fat_stream_t *stream);
/* Reads at the current position. Returns bytes read or a negative error. */
int fat_stream_read(fat_stream_t *stream, void *buf, uint32_t len);

/* Package manager interface: short names in the root, files only. */
typedef void (*fat_list_fn_t)(void *ctx, const fat_file_t *file);
int fat_list(fat_list_fn_t fn, void *ctx);
int fat_find(const char *name, fat_file_t *file);
int fat_read(const fat_file_t *file, void *buf, uint32_t len);

#endif
