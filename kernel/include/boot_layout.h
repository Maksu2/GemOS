#ifndef BOOT_LAYOUT_H
#define BOOT_LAYOUT_H

/*
 * Layout of the GemOS system disk (build/gemos.img, docs/GEMFS.md):
 *
 *   sector 0           stage 1 and the MBR partition table
 *   sectors 1-32       stage 2
 *   sectors 33-8191    the kernel image (header first, kernel/entry.S)
 *   sector 8192-       partition 1: GemFS (type 0x7F)
 *
 * Stage 2 (boot/stage2/loader.asm) and tools/mkgemfs keep their own copies
 * of these numbers.
 */
#define BOOT_KERNEL_LBA 33U
#define BOOT_AREA_SECTORS 8192U /* 4 MB: everything before the partition */
#define BOOT_KERNEL_MAX_SECTORS (BOOT_AREA_SECTORS - BOOT_KERNEL_LBA)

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
