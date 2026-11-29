#ifndef GPK_H
#define GPK_H

#include <stdint.h>

/*
 * GPK v1, a GemOS package file (docs/PACKAGES.md; tools/mkgpk makes them).
 * Little endian:
 *
 *   header      128 bytes, gpk_header_t
 *   file table  file_count entries of 64 bytes, gpk_entry_t
 *   file data   at the offsets the table gives
 *
 * crc32 covers everything after itself (bytes 16 to the end), and every
 * file has its own CRC-32 too.
 */

#define GPK_MAGIC "GPK1"
#define GPK_HEADER_SIZE 128U
#define GPK_ENTRY_SIZE 64U
#define GPK_MAX_FILES 16U
#define GPK_CRC_START 16U

#define GPK_KIND_SYSTEM 1U /* one file, KERNEL.BIN */
#define GPK_KIND_APP 2U

typedef struct {
  char magic[4];
  uint32_t header_size; /* GPK_HEADER_SIZE */
  uint32_t total_size;  /* bytes of the whole file */
  uint32_t crc32;
  uint8_t kind;
  uint8_t file_count;
  uint16_t reserved0;
  char name[16];    /* lower-case letters, digits and '-' */
  char title[32];   /* for Version Manager and the Apps menu */
  char version[24]; /* "1.2.0", "0.3.0-test.1" */
  char program[16]; /* app: the file the Apps menu starts */
  uint8_t reserved[20];
} __attribute__((packed)) gpk_header_t;

typedef struct {
  char name[48]; /* a GemFS name, no '/' */
  uint32_t offset;
  uint32_t size;
  uint32_t crc32;
  uint32_t reserved;
} __attribute__((packed)) gpk_entry_t;

_Static_assert(sizeof(gpk_header_t) == GPK_HEADER_SIZE, "GPK header");
_Static_assert(sizeof(gpk_entry_t) == GPK_ENTRY_SIZE, "GPK file entry");

#endif
