#ifndef GEMOS_FS_ABI_H
#define GEMOS_FS_ABI_H

#include <stdint.h>

#define GEMOS_NAME_BYTES 56U
#define GEMOS_PATH_BYTES 128U
#define GEMOS_DIRECTORY_PAGE 48U
#define GEMOS_FILE 1U
#define GEMOS_DIRECTORY 2U

typedef struct {
  uint32_t inode;
  uint32_t type;
  char name[GEMOS_NAME_BYTES];
} gemos_directory_entry_t;

typedef struct {
  uint32_t total;
  uint32_t generation;
  uint32_t count;
  gemos_directory_entry_t entries[GEMOS_DIRECTORY_PAGE];
} gemos_directory_page_t;

/* 1.1 directory entry metadata. The original page prefix remains valid. */
typedef struct {
  uint32_t size;
  uint32_t flags;
} gemos_directory_info_t;

typedef struct {
  gemos_directory_page_t page;
  gemos_directory_info_t info[GEMOS_DIRECTORY_PAGE];
} gemos_sized_directory_page_t;

#define GEMOS_ENTRY_INFO_UNKNOWN 0x80000000U
#define GEMOS_MEDIA_GEMFS 1U
#define GEMOS_MEDIA_USB 2U
#define GEMOS_MEDIA_CD 4U
#define GEMOS_OPEN_PAINT 1U
#define GEMOS_OPEN_WALLPAPER 2U
#define GEMOS_OPEN_CD_VERSIONS 3U

/*
 * Files of any size (GemFS: up to 2 GB less 4 KB), a part at a time:
 *
 *   SYS_file_read_at(path, offset, buffer, length): up to length bytes from
 *   offset; returns the number read, 0 at or past the end. No NUL is added.
 *
 *   SYS_file_write_at(path, offset, buffer, length): length bytes at offset
 *   of an existing file (SYS_file_write makes one, also an empty one); the
 *   file grows when they go past its end, and offset may be its size (to
 *   append) but not more (GEMOS_ERR_TOO_BIG). Returns length. Each call is
 *   whole or nothing: a crash leaves the file as it was before the call.
 *   Programs and system files are refused (GEMOS_ERR_DENIED).
 *
 *   SYS_file_info(path, gemos_file_info_t *info): type and size.
 *
 * SYS_file_read and SYS_file_write read and write whole files of any size
 * as well, as far as the program has memory for them.
 */
typedef struct {
  uint32_t type;  /* GEMOS_FILE or GEMOS_DIRECTORY */
  uint32_t size;  /* bytes; 0 for a directory */
  uint32_t flags; /* GEMOS_FILE_SYSTEM: a file of GemOS, read-only */
  uint32_t reserved;
} gemos_file_info_t;

#define GEMOS_FILE_SYSTEM 0x0001U

#endif
