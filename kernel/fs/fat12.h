#ifndef FAT12_H
#define FAT12_H

#include <stdint.h>

/*
 * FAT12 on the floppy in drive A, read only, root directory only: what
 * Version Manager needs to find packages on a disk made on any computer
 * (tools/mkfloppy, or copying files to a real floppy). Call between
 * floppy_begin() and floppy_end() (drivers/floppy.h).
 */

#define FAT12_NAME_MAX 12 /* "NAME.EXT" */

enum {
  FAT12_OK = 0,
  FAT12_ERR_FORMAT = -20,  /* no FAT12 file system on the disk */
  FAT12_ERR_NOENT = -21,   /* no such file in the root directory */
  FAT12_ERR_CORRUPT = -22, /* a cluster chain that makes no sense */
  FAT12_ERR_NOMEM = -23,
  /* floppy_read() errors pass through (FLOPPY_ERR_*) */
};

typedef struct {
  char name[FAT12_NAME_MAX + 1]; /* as on the disk: "GEMOS.GPK" */
  uint32_t size;
  uint16_t cluster; /* first cluster */
} fat12_file_t;

typedef void (*fat12_list_fn_t)(void *ctx, const fat12_file_t *file);

/* Read the boot sector, the FAT and the root directory (kept in the heap
 * until fat12_unmount). */
int fat12_mount(void);
void fat12_unmount(void);

/* Every file in the root directory (no directories, no volume label). */
int fat12_list(fat12_list_fn_t fn, void *ctx);
int fat12_find(const char *name, fat12_file_t *file);

/* Up to len bytes from the start of the file; returns the number read. */
int fat12_read(const fat12_file_t *file, void *buf, uint32_t len);

#endif
