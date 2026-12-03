#ifndef GEMOS_SETUP_ABI_H
#define GEMOS_SETUP_ABI_H

#include <stdint.h>

/*
 * The installer (GemOS Setup, docs/INSTALL.md). GemOS started from the
 * install floppy or the install CD runs in setup mode: it mounts no disk, and only then may
 * SYS_install and SYS_restart run (GEMOS_ERR_DENIED otherwise).
 *
 * SYS_disk_list (gemos_disk_info_t *out, max): the ATA disks; returns how
 * many there are.
 * SYS_install (index): makes that disk a GemOS system disk: the boot
 * loader and the kernel from the floppy, a partition table, and a fresh
 * GemFS on the rest of the disk (up to 128 GiB). Everything on it is lost.
 * The boot area comes from the medium GemOS started from: the install
 * floppy, or INSTALL.IMG on the install CD, which then comes out of its
 * drive. Returns GEMOS_INSTALLED_*; GEMOS_ERR_TOO_BIG for a disk under
 * GEMOS_DISK_MIN_SECTORS, GEMOS_ERR_NO_DISK / GEMOS_ERR_FORMAT when the
 * floppy or CD is missing or holds no GemOS kernel.
 * SYS_restart (): restarts the machine; does not return.
 */

#define GEMOS_DISK_LIST_MAX 4
#define GEMOS_DISK_MODEL_MAX 44
#define GEMOS_DISK_MIN_SECTORS 32768U /* 16 MB */

/* What SYS_install returns when it worked */
#define GEMOS_INSTALLED_FROM_FLOPPY 0
#define GEMOS_INSTALLED_FROM_CD 1         /* the CD is still in its drive */
#define GEMOS_INSTALLED_FROM_CD_EJECTED 2 /* the tray is open */

enum {
  GEMOS_DISK_EMPTY = 0, /* the first sector is all zero */
  GEMOS_DISK_GEMOS = 1, /* a GemOS system disk */
  GEMOS_DISK_GEMFS = 2, /* GemFS from sector 0, a data disk */
  GEMOS_DISK_OTHER = 3, /* something else: another system, or unknown */
};

typedef struct {
  uint32_t index;    /* for SYS_install */
  uint32_t sectors;  /* of 512 bytes */
  uint32_t contents; /* GEMOS_DISK_* */
  char model[GEMOS_DISK_MODEL_MAX];
} gemos_disk_info_t;

#endif
