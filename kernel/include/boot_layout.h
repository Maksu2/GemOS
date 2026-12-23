#ifndef BOOT_LAYOUT_H
#define BOOT_LAYOUT_H

#include <stdint.h>

/*
 * Layout of the GemOS system disk (build/gemos.img, docs/PACKAGES.md):
 *
 *   sector 0           stage 1, the loader record and the MBR partition table
 *   sectors 1-32       stage 2, its first home: where installing puts it
 *   sectors 33-8159    the kernel image (header first, kernel/entry.S)
 *   sectors 8160-8191  stage 2, its second home
 *   sector 8192-       partition 1: GemFS (type 0x7F)
 *
 * Both stages (boot/), the Makefile and tools/mkgemfs keep their own copies
 * of these numbers.
 */
#define BOOT_KERNEL_LBA 33U
#define BOOT_AREA_SECTORS 8192U /* 4 MB: everything before the partition */
#define BOOT_STAGE2_SECTORS 32U
#define BOOT_STAGE2_FIRST_LBA 1U
#define BOOT_STAGE2_SECOND_LBA (BOOT_AREA_SECTORS - BOOT_STAGE2_SECTORS)
#define BOOT_KERNEL_MAX_SECTORS (BOOT_STAGE2_SECOND_LBA - BOOT_KERNEL_LBA)

/* Sector 0: bytes 0-439 are stage 1, with the loader record at their end.
 * A disk signature that another system may have left (440-445), the
 * partition table and the boot signature stay as they are. */
#define BOOT_STAGE1_SIZE 440U
#define BOOT_LOADER_RECORD 424U

/* Which home stage 2 is in. An update writes a new stage 2 into the other
 * one and then this record: the running stage 2 becomes the previous one,
 * which stage 1 starts with Shift held down, or when it cannot read the
 * new one. Disks from before GemOS 1.1.1 have no record (zeros). */
#define BOOT_LOADER_RECORD_MAGIC "GEML"
typedef struct {
  char magic[4];
  uint32_t stage2_lba;
  uint32_t previous_lba;
} __attribute__((packed)) boot_loader_record_t;

#define MBR_PARTITION_TABLE 446U
#define MBR_PARTITION_TYPE_GEMFS 0x7FU

/* The kernel header at the start of the image (kernel/entry.S) */
#define KERNEL_HEADER_MAGIC_OFFSET 4U   /* "GEMK" */
#define KERNEL_HEADER_SIZE_OFFSET 8U    /* image bytes */
#define KERNEL_HEADER_VERSION_OFFSET 12U
#define KERNEL_VERSION_MAX 24U          /* NUL-padded text */

/* The version in the header of the running kernel, e.g. "0.3.0" */
extern const char gemos_kernel_version[KERNEL_VERSION_MAX];

#endif
