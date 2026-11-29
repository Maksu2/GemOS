#ifndef FAT_H
#define FAT_H

#include <stdint.h>

/*
 * FAT12, FAT16 and FAT32, read only, root directory only, on a disk of
 * 512-byte sectors read through a function (a USB stick: drivers/usb.h).
 * The file system is the whole disk or the first FAT partition of its MBR
 * partition table: what "MS-DOS (FAT)" with "Master Boot Record" in the
 * Disk Utility of a Mac makes, or Windows and Linux. 8.3 names; the Mac's
 * hidden "._NAME" companion files and hidden files are left out. The FAT
 * is read a sector at a time, as needed, so a big stick needs no more
 * memory than a small one.
 *
 * Between fat_mount and fat_unmount, one user at a time (the disk's own
 * begin/end keeps others away).
 */

#define FAT_NAME_MAX 12 /* "NAME.EXT" */

enum {
  FAT_OK = 0,
  FAT_ERR_FORMAT = -70,  /* no FAT file system on the disk */
  FAT_ERR_NOENT = -71,   /* no such file in the root directory */
  FAT_ERR_CORRUPT = -72, /* a cluster chain that makes no sense */
  FAT_ERR_NOMEM = -73,
  /* errors of the read function pass through */
};

typedef int (*fat_read_fn_t)(uint32_t lba, uint32_t count, void *buf);

typedef struct {
  char name[FAT_NAME_MAX + 1];
  uint32_t size;
  uint32_t cluster; /* first cluster */
} fat_file_t;

typedef void (*fat_list_fn_t)(void *ctx, const fat_file_t *file);

int fat_mount(fat_read_fn_t read, uint32_t disk_sectors);
void fat_unmount(void);

int fat_list(fat_list_fn_t fn, void *ctx);
int fat_find(const char *name, fat_file_t *file);

/* Up to len bytes from the start of the file; returns the number read. */
int fat_read(const fat_file_t *file, void *buf, uint32_t len);

/* "FAT12", "FAT16", "FAT32" while mounted */
const char *fat_kind(void);

#endif
