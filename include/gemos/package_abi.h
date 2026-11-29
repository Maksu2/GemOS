#ifndef GEMOS_PACKAGE_ABI_H
#define GEMOS_PACKAGE_ABI_H

#include <stdint.h>

/*
 * Packages (GPK, "GemOS PacKage", docs/PACKAGES.md) for Version Manager.
 *
 * SYS_package_list (source, gemos_package_info_t *out, max): fills up to max
 * entries and returns how many there are (more than max: the rest is cut),
 * or a GEMOS_ERR_* code.
 *   GEMOS_PACKAGE_INSTALLED: GemOS itself first, then the installed apps.
 *   GEMOS_PACKAGE_FLOPPY: every *.GPK file in the root directory of the
 *     FAT12 floppy in drive A; valid = 0 for a file that is not a package.
 *     GEMOS_ERR_NO_DISK without a drive or a disk, GEMOS_ERR_FORMAT for a
 *     disk without FAT12. Reads the disk: it takes a while.
 *   GEMOS_PACKAGE_CD: the same from the root directory of the ISO 9660 CD
 *     in the first CD drive that has one. GEMOS_ERR_NO_DISK without a CD
 *     drive or a CD, GEMOS_ERR_FORMAT for a CD without ISO 9660.
 *   GEMOS_PACKAGE_USB: the same from the first USB stick (FAT12/16/32, on
 *     the whole stick or in its first FAT partition). GEMOS_ERR_NO_DISK
 *     without a USB controller GemOS knows (OHCI) or a stick,
 *     GEMOS_ERR_FORMAT for a stick without FAT.
 *
 * SYS_package_install (const char *file, source): installs that package
 * from the floppy (GEMOS_PACKAGE_FLOPPY), the CD (_CD) or the stick (_USB). An
 * app goes to /Apps/<name>/ and into the Apps menu; GemOS itself replaces
 * the kernel on the system disk and runs after the next start.
 * GEMOS_ERR_FORMAT for a damaged package, GEMOS_ERR_DENIED when GemOS does
 * not start from the disk it would write to.
 */

#define GEMOS_PACKAGE_INSTALLED 0U
#define GEMOS_PACKAGE_FLOPPY 1U
#define GEMOS_PACKAGE_CD 2U
#define GEMOS_PACKAGE_USB 3U

#define GEMOS_PACKAGE_NAME_MAX 16    /* with the NUL */
#define GEMOS_PACKAGE_TITLE_MAX 32
#define GEMOS_PACKAGE_VERSION_MAX 24
#define GEMOS_PACKAGE_FILE_MAX 13    /* "NAME.EXT" and the NUL */
#define GEMOS_PACKAGE_LIST_MAX 32

enum {
  GEMOS_PACKAGE_SYSTEM = 1, /* GemOS: the kernel and its programs */
  GEMOS_PACKAGE_APP = 2,
};

typedef struct {
  char name[GEMOS_PACKAGE_NAME_MAX]; /* "gemos", "rustdemo" */
  char title[GEMOS_PACKAGE_TITLE_MAX];
  char version[GEMOS_PACKAGE_VERSION_MAX]; /* "0.3.0", "1.2.0-test.1" */
  char file[GEMOS_PACKAGE_FILE_MAX];       /* on the drive, else "" */
  uint8_t kind;   /* GEMOS_PACKAGE_*, 0 when not valid */
  uint8_t valid;  /* 1: a package header that makes sense */
  uint8_t source; /* GEMOS_PACKAGE_FLOPPY / _CD / _USB; 0 when installed */
  uint32_t size; /* bytes of the package file */
} gemos_package_info_t;

#endif
