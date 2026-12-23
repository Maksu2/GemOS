#ifndef GEMFS_H
#define GEMFS_H

#include <stddef.h>
#include <stdint.h>
#include <gemos/fs_abi.h>

/*
 * GemFS v3 (docs/GEMFS.md): files and directories on a whole ATA disk.
 *
 * gemfs_init() mounts the first disk whose superblock is valid. Disks are
 * made by tools/mkgemfs: the kernel never formats, and it never writes to
 * a disk it has not mounted. Without such a disk every call below returns
 * GEMFS_ERR_NOFS and the system runs the programs in the kernel image.
 *
 * Paths are names separated by '/' from the root (a leading '/' is
 * optional), at most GEMFS_PATH_MAX - 1 bytes. Names are 1..GEMFS_NAME_MAX
 * bytes, not "." or "..", case sensitive.
 *
 * Callers are task code (the GUI task, kernel tasks and syscalls), never
 * interrupt handlers. One task at a time works on the file system: a long
 * read or write lets other tasks run between blocks, but GemFS stays with
 * it until it is done, and another task that calls in waits until then.
 */
#define GEMFS_BLOCK_SIZE 4096U
#define GEMFS_NAME_MAX 55U
#define GEMFS_PATH_MAX 128U
/* 2 GB less a block: sizes and counts fit an int. v3 disks hold files of
 * up to 1036 blocks (12 direct + 1024 indirect), v4 the rest through the
 * double-indirect block. */
#define GEMFS_MAX_FILE_SIZE 0x7FFFF000U

#define GEMFS_TYPE_FILE 1U
#define GEMFS_TYPE_DIR 2U

/* A program seeded by the kernel: processes may not change it */
#define GEMFS_FLAG_SYSTEM 0x0001U

enum {
  GEMFS_OK = 0,
  GEMFS_ERR_NOFS = -1,     /* no file system mounted */
  GEMFS_ERR_NOENT = -2,    /* no such file or directory */
  GEMFS_ERR_EXIST = -3,    /* the name is taken */
  GEMFS_ERR_NOTDIR = -4,   /* a path component is not a directory */
  GEMFS_ERR_ISDIR = -5,    /* a directory where a file was expected */
  GEMFS_ERR_NOSPC = -6,    /* no free block, inode or directory slot */
  GEMFS_ERR_TOOBIG = -7,   /* larger than GEMFS_MAX_FILE_SIZE */
  GEMFS_ERR_NAME = -8,     /* bad path or name */
  GEMFS_ERR_IO = -9,       /* the disk failed */
  GEMFS_ERR_CORRUPT = -10, /* metadata that makes no sense */
  GEMFS_ERR_SOURCE = -11,  /* the caller's source or sink failed */
  GEMFS_ERR_DENIED = -12,  /* a process may not change it (gemfs_write_user) */
  GEMFS_ERR_STOPPED = -13, /* the calling process was killed while it waited */
  GEMFS_ERR_NOBOOT = -14,  /* the GemFS disk is not a system disk */
};

typedef struct {
  uint32_t inode;
  uint32_t type;
  uint32_t flags;
  uint32_t size;
  uint32_t version;
} gemfs_stat_t;

typedef struct {
  uint32_t inode;
  uint32_t type;
  char name[GEMFS_NAME_MAX + 1];
} gemfs_entry_t;

typedef struct {
  uint32_t total_blocks;
  uint32_t free_blocks;
  uint32_t total_inodes;
  uint32_t free_inodes;
} gemfs_usage_t;

/* Fills dst with len bytes of the new contents, starting at offset.
 * Returns 0, or non-zero to abandon the write. Must not call into GemFS. */
typedef int (*gemfs_source_t)(void *ctx, uint32_t offset, void *dst,
                              uint32_t len);

/* Takes len bytes of a file, starting at offset. Returns 0, or non-zero to
 * stop the read. Must not call into GemFS. */
typedef int (*gemfs_sink_t)(void *ctx, uint32_t offset, const void *src,
                            uint32_t len);

/* Called for each directory entry. Must not call into GemFS. */
typedef void (*gemfs_list_fn_t)(void *ctx, const gemfs_entry_t *entry);

void gemfs_init(void);
int gemfs_available(void);
/* The ATA device GemFS is mounted on, -1 for none. */
int gemfs_device(void);
/* A mounted volume completed its startup consistency check. */
int gemfs_boot_verified(void);
/* In-memory estimate, including metadata. Does not wait on disk I/O. */
int gemfs_space(uint32_t *total_kib, uint32_t *free_kib);

/* A fresh GemFS on sectors base.. of an ATA disk (the installer; the
 * caller allows writes to it). GEMFS_ERR_EXIST while a file system is
 * mounted, GEMFS_ERR_NOSPC when it is too small. */
int gemfs_format(int device, uint32_t base, uint32_t sectors,
                 const char *label);

/* Before power off: waits until a call in progress has finished, and no
 * call after it touches the disk (it waits forever). */
void gemfs_shutdown(void);

/* Changes with every modification, so a view knows when to reread. */
uint32_t gemfs_generation(void);
/* Called (in the task that made the change, with the lock still held)
 * after a GemFS call that changed the tree. It must not call GemFS. */
typedef void (*gemfs_change_hook_t)(void);
void gemfs_set_change_hook(gemfs_change_hook_t hook);

int gemfs_stat(const char *path, gemfs_stat_t *stat);

/* Up to len bytes of a file from offset; returns the number read. */
int gemfs_read(uint32_t inode, uint32_t offset, void *buf, uint32_t len);

/* The first limit bytes of a file (all of it if it is shorter), block by
 * block into sink; returns the number of bytes read. The file cannot
 * change half way, unlike with gemfs_stat() and then gemfs_read(). */
int gemfs_read_file(const char *path, uint32_t limit, gemfs_sink_t sink,
                    void *ctx);

/* len bytes of a file from offset (fewer at its end), block by block into
 * sink; returns the number read, 0 at or past the end. */
int gemfs_read_part(const char *path, uint32_t offset, uint32_t len,
                    gemfs_sink_t sink, void *ctx);

/* len bytes at offset of an existing file, which grows if they go past
 * its end; offset may not be past the end (GEMFS_ERR_TOOBIG). Only the
 * blocks the range touches are written anew, and the old ones stay until
 * the new ones are on the disk. Returns len. The _user variant refuses
 * programs and system files like gemfs_write_user. */
int gemfs_write_part(const char *path, uint32_t offset, uint32_t len,
                     gemfs_source_t source, void *ctx);
int gemfs_write_part_user(const char *path, uint32_t offset, uint32_t len,
                          gemfs_source_t source, void *ctx);

/* Create or replace a file. The old contents stay until the new ones are
 * on the disk. Returns the size written. */
int gemfs_write(const char *path, const void *data, uint32_t size,
                uint32_t flags, uint32_t version);
int gemfs_write_from(const char *path, uint32_t size, gemfs_source_t source,
                     void *ctx, uint32_t flags, uint32_t version);

/* gemfs_write_from for a process: a program (a name ending in ".ELF", in
 * any case) or a system file is never created or replaced. */
int gemfs_write_user(const char *path, uint32_t size, gemfs_source_t source,
                     void *ctx);

int gemfs_mkdir(const char *path);

/* Checks one component of a path. */
int gemfs_name_valid(const char *name);

/* Rename an entry in its directory. A different existing entry is never
 * replaced. Seeded system files keep their names. */
int gemfs_rename(const char *path, const char *new_name);

/* Delete a file, or a directory with everything in it. */
int gemfs_delete(const char *path);
/* For a process: the same, but GEMFS_ERR_DENIED when a system file or a
 * *.ELF is anywhere in the tree. */
int gemfs_delete_user(const char *path);
/* For a process: copy a file, or a directory with everything in it, to
 * dst, which must not exist. All or nothing: on an error the partial copy
 * is deleted. GEMFS_ERR_DENIED as for gemfs_delete_user, or for a *.ELF
 * dst; GEMFS_ERR_NAME for a directory into itself. */
int gemfs_copy_user(const char *src, const char *dst);

/* An external tree is supplied in preorder. Its first item has an empty
 * relative path. next returns 1 at end, 0 for an entry, or a GemFS error.
 * The destination must be absent. An interrupted import rolls back its tree. */
typedef struct {
  char relative[GEMFS_PATH_MAX];
  uint32_t size;
  int directory;
} gemfs_import_entry_t;
typedef int (*gemfs_import_next_t)(void *ctx, gemfs_import_entry_t *entry);
int gemfs_import_tree(const char *path, gemfs_import_next_t next,
                      gemfs_source_t source, void *ctx);

/* Call fn for every entry of a directory; returns the number of entries.
 * If requested, capture the generation while still holding the lock. */
int gemfs_list(const char *path, gemfs_list_fn_t fn, void *ctx,
               uint32_t *listed_generation);

/* Read the size and protection bits only for the requested page. The
 * listing and metadata are collected under the same GemFS lock. */
int gemfs_list_sized(const char *path, gemfs_list_fn_t fn, void *ctx,
                     uint32_t *generation, uint32_t first,
                     gemos_directory_info_t *info);

int gemfs_usage(gemfs_usage_t *usage);

/* A new kernel image for the next boot, written to the boot area in front
 * of the GemFS partition. GEMFS_ERR_NOBOOT unless GemFS is in a partition
 * behind a boot area that already starts with a kernel header;
 * GEMFS_ERR_TOOBIG when it does not fit there. */
int gemfs_write_boot_kernel(const uint8_t *image, uint32_t size);

/* The loader that belongs to the running kernel (stage 1 is a sector,
 * stage 2 BOOT_STAGE2_SECTORS of them), on the disk it runs from, for the
 * next start. running is the sector this start read its stage 2 from, 0 if
 * unknown. Returns the sector of the new stage 2, 0 when the disk already
 * has this loader (nothing is written then), or GEMFS_ERR_*:
 * GEMFS_ERR_NOBOOT unless the disk starts with a loader of GemOS. */
int gemfs_update_boot_loader(const uint8_t *stage1, const uint8_t *stage2,
                             uint32_t running);

/* Short English description of a GEMFS_ERR_* code, for logs. */
const char *gemfs_error(int error);

#endif /* GEMFS_H */
