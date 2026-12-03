#ifndef ISO9660_H
#define ISO9660_H

#include <stdint.h>

/*
 * ISO 9660 on a CD, read only, root directory only: the install CD
 * (tools/mkiso) and any CD with GemOS packages burned on another computer.
 * Names as on the disc without the ";1" version ("GEMOS.GPK"); no Joliet
 * or Rock Ridge names.
 *
 * iso_open() finds the first CD drive with an ISO 9660 disc and keeps it
 * (atapi_begin) until iso_close(); everything else runs in between.
 */

#define ISO_NAME_MAX 31

enum {
  ISO_OK = 0,
  ISO_ERR_FORMAT = -50, /* no ISO 9660 file system on the disc */
  ISO_ERR_NOENT = -51,  /* no such file in the root directory */
  ISO_ERR_NOMEM = -52,
  /* atapi_*() errors pass through (ATAPI_ERR_*) */
};

typedef struct {
  char name[ISO_NAME_MAX + 1];
  uint32_t lba;  /* first 2048-byte sector */
  uint32_t size; /* bytes */
} iso_file_t;

typedef void (*iso_list_fn_t)(void *ctx, const iso_file_t *file);

/* *drive: the CD drive it uses (for atapi_eject later); may be NULL. On
 * an error nothing stays open; the error is the one of the last drive
 * tried (ATAPI_ERR_NO_DRIVE when there is none). */
int iso_open(int *drive);
void iso_close(void);

/* Every file in the root directory (no directories). */
int iso_list(iso_list_fn_t fn, void *ctx);
int iso_find(const char *name, iso_file_t *file);

/* Up to len bytes from offset in the file; returns the number read. */
int iso_read(const iso_file_t *file, uint32_t offset, void *buf, uint32_t len);

/* Short English description of an ISO_ERR_* or ATAPI_ERR_* code. */
const char *iso_error(int error);

#endif
