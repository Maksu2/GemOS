#include <gemos/utf8.h>
/*
 * GemFS v3, the format is in docs/GEMFS.md.
 *
 * The whole bitmap and a bitmap of used inodes stay in memory; inodes,
 * directories and data are read from the disk when needed. Writes follow
 * the update order of docs/GEMFS.md: a crash leaves at worst blocks or
 * inodes marked used that nothing points to, never a pointer to a free
 * block. The next mount frees them (gemfs_reclaim).
 *
 * The scratch buffers below are shared by all calls: a function that
 * fills one never calls another function that uses the same buffer, and
 * the lock keeps other tasks out while a call is not done.
 */
#include "gemfs.h"
#include "copy_job.h"

#include "../../drivers/ata.h"
#include "../../drivers/serial.h"
#include "../include/boot_layout.h"
#include "../include/heap.h"
#include "../scheduler.h"
#include "crc32.h"
#include <string.h>

#define SECTOR_SIZE 512U
#define SECTORS_PER_BLOCK (GEMFS_BLOCK_SIZE / SECTOR_SIZE)
#define BITS_PER_BLOCK (GEMFS_BLOCK_SIZE * 8U)
#define INODE_SIZE 128U
#define INODES_PER_BLOCK (GEMFS_BLOCK_SIZE / INODE_SIZE)
#define INODES_PER_SECTOR (SECTOR_SIZE / INODE_SIZE)
#define ENTRY_SIZE 64U
#define ENTRIES_PER_BLOCK (GEMFS_BLOCK_SIZE / ENTRY_SIZE)
#define DIRECT 12U
#define POINTERS (GEMFS_BLOCK_SIZE / 4U)
/* blocks DIRECT.. through the indirect block, DOUBLE_START.. through the
 * double-indirect block (v4) and its tables of POINTERS each */
#define DOUBLE_START (DIRECT + POINTERS)
#define MAX_FILE_BLOCKS \
  ((GEMFS_MAX_FILE_SIZE + GEMFS_BLOCK_SIZE - 1U) / GEMFS_BLOCK_SIZE)
/* 128 GiB, what LBA28 reaches */
#define MAX_FS_BLOCKS (1U << 25)
#define MIN_INODES 64U
/* the kernel reads the whole inode table at mount: 2 MB at most */
#define MAX_INODES 16384U
#define GEMFS_V3 3U
#define GEMFS_V4 4U
#define ROOT 1U
#define TYPE_FREE 0U
#define MAX_DEPTH (GEMFS_PATH_MAX / 2U) /* "a/b/c...": 2 bytes a level */

static const char gemfs_magic[8] = {'G', 'E', 'M', 'O', 'S', '-', 'F', 'S'};

typedef struct {
  char magic[8];
  uint32_t version;
  uint32_t block_size;
  uint32_t total_blocks;
  uint32_t bitmap_start;
  uint32_t bitmap_blocks;
  uint32_t inode_start;
  uint32_t inode_blocks;
  uint32_t inode_count;
  uint32_t data_start;
  uint32_t root_inode;
  char label[16];
  /* v4: more bitmap blocks in the data area, for blocks past what the
   * bitmap after the superblock covers (a file system that grew); 0 and 0
   * when there are none, always in v3 */
  uint32_t bitmap2_start;
  uint32_t bitmap2_blocks;
  uint8_t reserved[436];
  uint32_t checksum;
} __attribute__((packed)) gemfs_super_t;

typedef struct {
  uint16_t type;
  uint16_t flags;
  uint32_t size;
  uint32_t parent;
  uint32_t version;
  uint32_t direct[DIRECT];
  uint32_t indirect;
  uint32_t indirect2; /* v4: a table of POINTERS indirect tables, 0 = none */
  uint32_t reserved[14];
} __attribute__((packed)) gemfs_inode_t;

typedef struct {
  uint32_t inode;
  uint8_t type;
  uint8_t reserved[3];
  char name[56];
} __attribute__((packed)) gemfs_dirent_t;

_Static_assert(sizeof(gemfs_super_t) == SECTOR_SIZE, "superblock size");
_Static_assert(sizeof(gemfs_inode_t) == INODE_SIZE, "inode size");
_Static_assert(sizeof(gemfs_dirent_t) == ENTRY_SIZE, "entry size");
_Static_assert(SECTOR_SIZE % ENTRY_SIZE == 0, "entries fit within sectors");

static int boot_verified;
static int fs_device = -1; /* mounted ATA device, -1 = none */
static uint32_t fs_base;     /* first sector of the file system */
static uint32_t fs_sectors;  /* sectors from fs_base to the end of it */
static gemfs_super_t sb;
static uint8_t *bitmap;     /* sb.bitmap_blocks blocks */
static uint8_t *inode_used; /* one bit per inode */
static uint32_t free_blocks;
static uint32_t free_inodes;
static uint32_t alloc_hint;
static uint32_t generation;
static uint32_t dirty_lo = 0xFFFFFFFFU; /* bitmap sectors to write */
static uint32_t dirty_hi;

/* The pointer tables of one file, read from the disk: the indirect block
 * or the table of the double-indirect block in ind, the double-indirect
 * block in top; 0 = nothing cached. */
typedef struct {
  uint32_t ind[POINTERS];
  uint32_t ind_block;
  uint32_t top[POINTERS];
  uint32_t top_block;
} map_cache_t;

static uint8_t data_buf[GEMFS_BLOCK_SIZE];  /* file data */
static uint8_t dir_buf[GEMFS_BLOCK_SIZE];   /* directory blocks */
static map_cache_t map;                     /* the file being read */
static uint8_t sector_buf[SECTOR_SIZE];     /* superblock, inode sectors */

static int super_write(void);

/* -- lock -------------------------------------------------------------------- */

/*
 * Every public call that touches the disk holds the lock from start to end.
 * A long read or write gives up the CPU between blocks (fs_pause), and a
 * task that calls in meanwhile sleeps until the holder is done. The GUI
 * task must not sleep that way: while it waits, a process could change
 * what it is in the middle of (open a window, say). It hands the CPU to
 * the holder instead, which then runs alone until it is done and hands
 * the CPU straight back.
 */
_Static_assert(MAX_TASKS <= 32, "one bit per task in lock_waiters");

static int lock_owner = -1;   /* task that holds the lock, -1 = none */
static uint32_t lock_waiters; /* tasks asleep in fs_lock, one bit each */
static uint8_t gui_waiting;   /* the GUI task waits for the lock */
static uint32_t locked_generation;    /* generation when the lock was taken */
static gemfs_change_hook_t change_hook; /* told after a call that changed GemFS */

void gemfs_set_change_hook(gemfs_change_hook_t hook) { change_hook = hook; }

static int fs_lock(void) {
  uint32_t me = scheduler_current_task();

  while (lock_owner >= 0) {
    if (scheduler_kill_pending() || copy_job_cancelled()) {
      lock_waiters &= ~(1U << me);
      return GEMFS_ERR_STOPPED;
    }
    scheduler_block_current(0);
    if (me == TASK_GUI) {
      gui_waiting = 1;
      scheduler_yield_to((uint32_t)lock_owner);
    } else {
      lock_waiters |= 1U << me;
      scheduler_yield();
    }
  }
  lock_owner = (int)me;
  lock_waiters &= ~(1U << me);
  locked_generation = generation;
  return GEMFS_OK;
}

static void fs_unlock(void) {
  uint32_t waiters = lock_waiters;

  if (change_hook && generation != locked_generation) {
    change_hook(); /* only queues events: no GemFS call, no yield */
  }
  lock_owner = -1;
  lock_waiters = 0;
  for (uint32_t task = 0; waiters != 0; ++task, waiters >>= 1) {
    if (waiters & 1U) {
      scheduler_wake(task);
    }
  }
  if (gui_waiting) {
    gui_waiting = 0;
    scheduler_wake(TASK_GUI);
    scheduler_yield_to(TASK_GUI);
  } else {
    scheduler_preempt_point(); /* a task just woken may want the lock */
  }
}

/* Between two blocks of a long read or write: other tasks may run, except
 * while the GUI task waits for the lock. */
static void fs_pause(void) {
  if (!gui_waiting) {
    scheduler_preempt_point();
  }
}

/* -- disk ------------------------------------------------------------------ */

/* Sectors of the file system: on a partitioned disk they start at the
 * partition (fs_base), never before it. */
static int dev_read(uint32_t lba, uint32_t sectors, void *buf) {
  return ata_read(fs_device, fs_base + lba, sectors, buf) == ATA_OK
             ? GEMFS_OK
             : GEMFS_ERR_IO;
}

static int dev_write(uint32_t lba, uint32_t sectors, const void *buf) {
  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  return ata_write(fs_device, fs_base + lba, sectors, buf) == ATA_OK
             ? GEMFS_OK
             : GEMFS_ERR_IO;
}

static int block_read(uint32_t block, void *buf) {
  return dev_read(block * SECTORS_PER_BLOCK, SECTORS_PER_BLOCK, buf);
}

static int in_bitmap2(uint32_t block) {
  return block >= sb.bitmap2_start &&
         block - sb.bitmap2_start < sb.bitmap2_blocks;
}

/* A block files and directories may use: not the superblock, a bitmap or
 * the inode table. */
static int data_block_ok(uint32_t block) {
  return block >= sb.data_start && block < sb.total_blocks &&
         !in_bitmap2(block);
}

/* Blocks of files and directories only: a bad block number can never
 * overwrite the superblock, the bitmap or the inode table. */
static int block_write(uint32_t block, const void *buf) {
  if (!data_block_ok(block)) {
    return GEMFS_ERR_CORRUPT;
  }
  return dev_write(block * SECTORS_PER_BLOCK, SECTORS_PER_BLOCK, buf);
}

/* -- block bitmap ------------------------------------------------------------ */

static int block_in_use(uint32_t block) {
  return (bitmap[block / 8U] >> (block % 8U)) & 1U;
}

static void block_mark(uint32_t block, int used) {
  uint32_t sector = block / 8U / SECTOR_SIZE;

  if (used) {
    bitmap[block / 8U] |= (uint8_t)(1U << (block % 8U));
  } else {
    bitmap[block / 8U] &= (uint8_t)~(1U << (block % 8U));
  }
  if (dirty_lo == 0xFFFFFFFFU) {
    dirty_lo = sector;
    dirty_hi = sector;
  } else if (sector < dirty_lo) {
    dirty_lo = sector;
  } else if (sector > dirty_hi) {
    dirty_hi = sector;
  }
}

/* Where sector s of the bitmap in memory goes: the bitmap after the
 * superblock, then (v4) the blocks at bitmap2_start. */
static uint32_t bitmap_sector_lba(uint32_t sector) {
  uint32_t first = sb.bitmap_blocks * SECTORS_PER_BLOCK;

  return sector < first ? sb.bitmap_start * SECTORS_PER_BLOCK + sector
                        : sb.bitmap2_start * SECTORS_PER_BLOCK + sector - first;
}

/* Write the changed bitmap sectors. */
static int bitmap_sync(void) {
  int result = GEMFS_OK;

  if (dirty_lo == 0xFFFFFFFFU) {
    return GEMFS_OK;
  }
  for (uint32_t s = dirty_lo; s <= dirty_hi && result == GEMFS_OK; ++s) {
    result = dev_write(bitmap_sector_lba(s), 1, bitmap + s * SECTOR_SIZE);
  }
  dirty_lo = 0xFFFFFFFFU;
  dirty_hi = 0;
  return result;
}

static uint32_t block_alloc(void) {
  uint32_t span = sb.total_blocks - sb.data_start;

  if (free_blocks == 0U) {
    return 0;
  }
  for (uint32_t i = 0; i < span; ++i) {
    uint32_t block = sb.data_start + (alloc_hint + i) % span;

    if (block % 8U == 0U && bitmap[block / 8U] == 0xFFU &&
        span - i >= 8U) {
      i += 7U; /* a full byte: eight blocks in use */
      continue;
    }
    if (!block_in_use(block)) {
      block_mark(block, 1);
      free_blocks--;
      alloc_hint = block + 1U - sb.data_start;
      return block;
    }
  }
  return 0;
}

static void block_release(uint32_t block) {
  if (data_block_ok(block) && block_in_use(block)) {
    block_mark(block, 0);
    free_blocks++;
  }
}

/* -- inodes ---------------------------------------------------------------- */

static int inode_ok(uint32_t number) {
  return number >= ROOT && number < sb.inode_count;
}

static uint32_t inode_lba(uint32_t number) {
  return (sb.inode_start + number / INODES_PER_BLOCK) * SECTORS_PER_BLOCK +
         (number % INODES_PER_BLOCK) / INODES_PER_SECTOR;
}

static int inode_read(uint32_t number, gemfs_inode_t *inode) {
  int result;

  if (!inode_ok(number)) {
    return GEMFS_ERR_CORRUPT;
  }
  result = dev_read(inode_lba(number), 1, sector_buf);
  if (result == GEMFS_OK) {
    memcpy(inode, sector_buf + (number % INODES_PER_SECTOR) * INODE_SIZE,
           INODE_SIZE);
  }
  return result;
}

static int inode_write(uint32_t number, const gemfs_inode_t *inode) {
  int result;

  if (!inode_ok(number)) {
    return GEMFS_ERR_CORRUPT;
  }
  result = dev_read(inode_lba(number), 1, sector_buf);
  if (result == GEMFS_OK) {
    memcpy(sector_buf + (number % INODES_PER_SECTOR) * INODE_SIZE, inode,
           INODE_SIZE);
    result = dev_write(inode_lba(number), 1, sector_buf);
  }
  return result;
}

static uint32_t inode_alloc(void) {
  for (uint32_t number = ROOT + 1U; number < sb.inode_count; ++number) {
    if (!(inode_used[number / 8U] & (1U << (number % 8U)))) {
      inode_used[number / 8U] |= (uint8_t)(1U << (number % 8U));
      free_inodes--;
      return number;
    }
  }
  return 0;
}

static void inode_release(uint32_t number) {
  if (inode_ok(number) && number != ROOT &&
      (inode_used[number / 8U] & (1U << (number % 8U)))) {
    inode_used[number / 8U] &= (uint8_t)~(1U << (number % 8U));
    free_inodes++;
  }
}

static uint32_t inode_block_count(const gemfs_inode_t *inode) {
  return (inode->size + GEMFS_BLOCK_SIZE - 1U) / GEMFS_BLOCK_SIZE;
}

static void map_forget(map_cache_t *cache) {
  cache->ind_block = 0;
  cache->top_block = 0;
}

static int map_load(uint32_t block, uint32_t *table, uint32_t *cached) {
  int result;

  if (!data_block_ok(block)) {
    return GEMFS_ERR_CORRUPT;
  }
  if (*cached == block) {
    return GEMFS_OK;
  }
  result = block_read(block, table);
  *cached = result == GEMFS_OK ? block : 0U;
  return result;
}

/* Disk block of block `index` of an inode, through cache's tables. */
static int inode_map_with(map_cache_t *cache, const gemfs_inode_t *inode,
                          uint32_t index, uint32_t *block) {
  uint32_t found;
  int result;

  if (index >= inode_block_count(inode) || index >= MAX_FILE_BLOCKS) {
    return GEMFS_ERR_CORRUPT;
  }
  if (index < DIRECT) {
    found = inode->direct[index];
  } else if (index < DOUBLE_START) {
    result = map_load(inode->indirect, cache->ind, &cache->ind_block);
    if (result != GEMFS_OK) {
      return result;
    }
    found = cache->ind[index - DIRECT];
  } else {
    uint32_t rest = index - DOUBLE_START;

    result = map_load(inode->indirect2, cache->top, &cache->top_block);
    if (result == GEMFS_OK) {
      result = map_load(cache->top[rest / POINTERS], cache->ind,
                        &cache->ind_block);
    }
    if (result != GEMFS_OK) {
      return result;
    }
    found = cache->ind[rest % POINTERS];
  }
  if (!data_block_ok(found)) {
    return GEMFS_ERR_CORRUPT;
  }
  *block = found;
  return GEMFS_OK;
}

static int inode_map(const gemfs_inode_t *inode, uint32_t index,
                     uint32_t *block) {
  return inode_map_with(&map, inode, index, block);
}

/* Tables of POINTERS blocks under the double-indirect block of a file of
 * `count` blocks. */
static uint32_t double_tables(uint32_t count) {
  return count > DOUBLE_START ? (count - DOUBLE_START + POINTERS - 1U) / POINTERS
                              : 0U;
}

/* The blocks of an inode that hold pointers rather than data: the indirect
 * block, the double-indirect block and its tables. fn gets each one; the
 * first nonzero result ends the walk and is returned. */
typedef int (*pointer_fn_t)(uint32_t block, void *ctx);

static int inode_pointer_blocks(const gemfs_inode_t *inode, pointer_fn_t fn,
                                void *ctx) {
  uint32_t count = inode_block_count(inode);
  uint32_t tables = double_tables(count);
  int result;

  if (count > DIRECT) {
    result = fn(inode->indirect, ctx);
    if (result != 0) {
      return result;
    }
  }
  if (tables == 0U) {
    return 0;
  }
  result = fn(inode->indirect2, ctx);
  if (result == 0) {
    result = map_load(inode->indirect2, map.top, &map.top_block);
  }
  for (uint32_t i = 0; i < tables && result == 0; ++i) {
    result = fn(map.top[i], ctx);
  }
  return result;
}

static int release_pointer_block(uint32_t block, void *ctx) {
  (void)ctx;
  block_release(block);
  return 0;
}

/* Mark every block of an inode free (in memory; bitmap_sync writes). */
static void inode_release_blocks(const gemfs_inode_t *inode) {
  uint32_t count = inode_block_count(inode);

  for (uint32_t i = 0; i < count && i < MAX_FILE_BLOCKS; ++i) {
    uint32_t block;

    if (inode_map(inode, i, &block) == GEMFS_OK) {
      block_release(block);
    }
  }
  (void)inode_pointer_blocks(inode, release_pointer_block, NULL);
}

/* -- paths ------------------------------------------------------------------- */

static int name_valid(const char *name, size_t length) {
  return length > 0 && length <= GEMFS_NAME_MAX &&
         !(length == 1 && name[0] == '.') &&
         !(length == 2 && name[0] == '.' && name[1] == '.');
}

int gemfs_name_valid(const char *name) {
  return name && name_valid(name, strlen(name)) && !strrchr(name, '/');
}

/* Check a whole path; *rest points past the leading '/'. */
static int path_check(const char *path, const char **rest) {
  size_t length;

  if (path == NULL) {
    return GEMFS_ERR_NAME;
  }
  length = strlen(path);
  if (length >= GEMFS_PATH_MAX) {
    return GEMFS_ERR_NAME;
  }
  *rest = path[0] == '/' ? path + 1 : path;
  return GEMFS_OK;
}

/* Copy the next name of *path into name and move past it. Returns 1 for a
 * name, 0 at the end, GEMFS_ERR_NAME for an empty or bad name. */
static int path_next(const char **path, char name[GEMFS_NAME_MAX + 1]) {
  const char *p = *path;
  size_t length = 0;

  if (*p == '\0') {
    return 0;
  }
  while (p[length] != '\0' && p[length] != '/') {
    length++;
  }
  if (!name_valid(p, length)) {
    return GEMFS_ERR_NAME;
  }
  memcpy(name, p, length);
  name[length] = '\0';
  p += length;
  if (*p == '/') {
    p++; /* one trailing '/' is allowed */
  }
  *path = p;
  return 1;
}

typedef struct {
  uint32_t lba;
  uint32_t offset;
} dirent_location_t;

/* Look name up in a directory and optionally locate its entry on disk. */
static int dir_find(const gemfs_inode_t *dir, const char *name,
                    uint32_t *number, uint32_t *type, dirent_location_t *where) {
  uint32_t blocks = inode_block_count(dir);

  *number = 0;
  for (uint32_t i = 0; i < blocks; ++i) {
    uint32_t block;
    int result = inode_map(dir, i, &block);

    if (result == GEMFS_OK) {
      result = block_read(block, dir_buf);
    }
    if (result != GEMFS_OK) {
      return result;
    }
    for (uint32_t slot = 0; slot < ENTRIES_PER_BLOCK; ++slot) {
      const gemfs_dirent_t *entry =
          (const gemfs_dirent_t *)(dir_buf + slot * ENTRY_SIZE);

      if (entry->inode != 0 &&
          strncmp(entry->name, name, sizeof(entry->name)) == 0) {
        if (!inode_ok(entry->inode) || entry->inode == ROOT) {
          return GEMFS_ERR_CORRUPT;
        }
        *number = entry->inode;
        if (type) {
          *type = entry->type;
        }
        if (where) {
          uint32_t offset = slot * ENTRY_SIZE;
          where->lba = block * SECTORS_PER_BLOCK + offset / SECTOR_SIZE;
          where->offset = offset % SECTOR_SIZE;
        }
        return GEMFS_OK;
      }
    }
  }
  return GEMFS_OK;
}

/* Walk a path. With want_parent, stop before the last name: *number is the
 * directory that should hold it and last receives the name. */
static int path_walk(const char *path, int want_parent, uint32_t *number,
                     char last[GEMFS_NAME_MAX + 1]) {
  char name[GEMFS_NAME_MAX + 1];
  const char *rest;
  uint32_t current = ROOT;
  int result = path_check(path, &rest);

  if (result != GEMFS_OK) {
    return result;
  }
  for (;;) {
    gemfs_inode_t dir;
    uint32_t next;

    result = path_next(&rest, name);
    if (result < 0) {
      return result;
    }
    if (result == 0) {
      if (want_parent) {
        return GEMFS_ERR_NAME; /* the root has no name to create */
      }
      *number = current;
      return GEMFS_OK;
    }
    result = inode_read(current, &dir);
    if (result != GEMFS_OK) {
      return result;
    }
    if (dir.type != GEMFS_TYPE_DIR) {
      return GEMFS_ERR_NOTDIR;
    }
    if (want_parent && *rest == '\0') {
      memcpy(last, name, sizeof(name));
      *number = current;
      return GEMFS_OK;
    }
    result = dir_find(&dir, name, &next, NULL, NULL);
    if (result != GEMFS_OK) {
      return result;
    }
    if (next == 0) {
      return GEMFS_ERR_NOENT;
    }
    current = next;
  }
}

/* -- directories -------------------------------------------------------------- */

/* Add an entry to directory dir_number. */
static int dir_add(uint32_t dir_number, const char *name, uint32_t number,
                   uint32_t type) {
  gemfs_inode_t dir;
  uint32_t blocks;
  uint32_t block = 0;
  /* Legacy entries may contain arbitrary bytes. Enforce UTF-8 on new names
   * without preventing access to or renaming of existing entries. */
  if (!gemos_utf8_valid(name, strlen(name))) return GEMFS_ERR_NAME;
  int result = inode_read(dir_number, &dir);

  if (result != GEMFS_OK) {
    return result;
  }
  blocks = inode_block_count(&dir);
  for (uint32_t i = 0; i < blocks; ++i) {
    result = inode_map(&dir, i, &block);
    if (result == GEMFS_OK) {
      result = block_read(block, dir_buf);
    }
    if (result != GEMFS_OK) {
      return result;
    }
    for (uint32_t slot = 0; slot < ENTRIES_PER_BLOCK; ++slot) {
      gemfs_dirent_t *entry = (gemfs_dirent_t *)(dir_buf + slot * ENTRY_SIZE);

      if (entry->inode == 0) {
        memset(entry, 0, sizeof(*entry));
        entry->inode = number;
        entry->type = (uint8_t)type;
        strncpy(entry->name, name, sizeof(entry->name));
        return block_write(block, dir_buf);
      }
    }
  }

  /* all blocks full: one more block (directories use direct blocks only) */
  if (blocks >= DIRECT) {
    return GEMFS_ERR_NOSPC;
  }
  block = block_alloc();
  if (block == 0) {
    return GEMFS_ERR_NOSPC;
  }
  result = bitmap_sync();
  if (result == GEMFS_OK) {
    gemfs_dirent_t *entry = (gemfs_dirent_t *)dir_buf;

    memset(dir_buf, 0, sizeof(dir_buf));
    entry->inode = number;
    entry->type = (uint8_t)type;
    strncpy(entry->name, name, sizeof(entry->name));
    result = block_write(block, dir_buf);
  }
  if (result == GEMFS_OK) {
    dir.direct[blocks] = block;
    dir.size += GEMFS_BLOCK_SIZE;
    result = inode_write(dir_number, &dir);
  }
  if (result != GEMFS_OK) {
    block_release(block);
    (void)bitmap_sync();
  }
  return result;
}

/* Remove the entry for inode number from directory dir_number. */
static int dir_remove(uint32_t dir_number, uint32_t number) {
  gemfs_inode_t dir;
  uint32_t blocks;
  int result = inode_read(dir_number, &dir);

  if (result != GEMFS_OK) {
    return result;
  }
  blocks = inode_block_count(&dir);
  for (uint32_t i = 0; i < blocks; ++i) {
    uint32_t block;

    result = inode_map(&dir, i, &block);
    if (result == GEMFS_OK) {
      result = block_read(block, dir_buf);
    }
    if (result != GEMFS_OK) {
      return result;
    }
    for (uint32_t slot = 0; slot < ENTRIES_PER_BLOCK; ++slot) {
      gemfs_dirent_t *entry = (gemfs_dirent_t *)(dir_buf + slot * ENTRY_SIZE);

      if (entry->inode == number) {
        memset(entry, 0, sizeof(*entry));
        return block_write(block, dir_buf);
      }
    }
  }
  return GEMFS_ERR_CORRUPT;
}

/* First entry of a directory, *number = 0 if it is empty. */
static int dir_first(uint32_t dir_number, uint32_t *number) {
  gemfs_inode_t dir;
  uint32_t blocks;
  int result = inode_read(dir_number, &dir);

  *number = 0;
  if (result != GEMFS_OK) {
    return result;
  }
  blocks = inode_block_count(&dir);
  for (uint32_t i = 0; i < blocks; ++i) {
    uint32_t block;

    result = inode_map(&dir, i, &block);
    if (result == GEMFS_OK) {
      result = block_read(block, dir_buf);
    }
    if (result != GEMFS_OK) {
      return result;
    }
    for (uint32_t slot = 0; slot < ENTRIES_PER_BLOCK; ++slot) {
      const gemfs_dirent_t *entry =
          (const gemfs_dirent_t *)(dir_buf + slot * ENTRY_SIZE);

      if (entry->inode != 0) {
        if (!inode_ok(entry->inode) || entry->inode == ROOT) {
          return GEMFS_ERR_CORRUPT;
        }
        *number = entry->inode;
        return GEMFS_OK;
      }
    }
  }
  return GEMFS_OK;
}

/* -- mounting ------------------------------------------------------------------ */

/* Bitmap blocks for a file system of `total` blocks. */
static uint32_t bitmap_blocks_for(uint32_t total) {
  return (total + BITS_PER_BLOCK - 1U) / BITS_PER_BLOCK;
}

/* v3, and v4 before it grew: the bitmap after the superblock covers every
 * block. A v4 file system that grew past what it covers has the rest at
 * bitmap2_start, in its data area. */
static const char *gemfs_check_super(const gemfs_super_t *s,
                                     uint32_t disk_sectors) {
  uint32_t inode_blocks;
  uint32_t covered;

  if (memcmp(s->magic, gemfs_magic, sizeof(gemfs_magic)) != 0) {
    return "no GemFS signature";
  }
  if ((s->version != GEMFS_V3 && s->version != GEMFS_V4) ||
      s->block_size != GEMFS_BLOCK_SIZE) {
    return "unsupported GemFS version";
  }
  if (crc32(s, offsetof(gemfs_super_t, checksum)) != s->checksum) {
    return "superblock checksum mismatch";
  }
  if (s->inode_count < MIN_INODES || s->inode_count > MAX_INODES ||
      s->inode_count % INODES_PER_BLOCK != 0 || s->root_inode != ROOT) {
    return "bad inode table";
  }
  if (s->total_blocks > MAX_FS_BLOCKS ||
      s->total_blocks > disk_sectors / SECTORS_PER_BLOCK) {
    return "larger than the disk";
  }
  inode_blocks = s->inode_count / INODES_PER_BLOCK;
  if (s->bitmap_start != 1U || s->bitmap_blocks == 0U ||
      s->bitmap_blocks > bitmap_blocks_for(MAX_FS_BLOCKS) ||
      s->inode_start != 1U + s->bitmap_blocks ||
      s->inode_blocks != inode_blocks ||
      s->data_start != s->inode_start + inode_blocks ||
      s->data_start >= s->total_blocks) {
    return "inconsistent layout";
  }
  covered = s->bitmap_blocks * BITS_PER_BLOCK;
  if (s->bitmap2_blocks == 0U) {
    if (s->bitmap2_start != 0U || covered < s->total_blocks ||
        (s->version == GEMFS_V3 &&
         s->bitmap_blocks != bitmap_blocks_for(s->total_blocks))) {
      return "inconsistent layout";
    }
  } else if (s->version != GEMFS_V4 || covered >= s->total_blocks ||
             s->bitmap2_blocks !=
                 bitmap_blocks_for(s->total_blocks - covered) ||
             s->bitmap2_start < s->data_start ||
             s->bitmap2_start > s->total_blocks - s->bitmap2_blocks) {
    return "inconsistent bitmap extension";
  }
  return NULL;
}

static void gemfs_unmount_memory(void) {
  if (bitmap != NULL) {
    kfree(bitmap);
    bitmap = NULL;
  }
  if (inode_used != NULL) {
    kfree(inode_used);
    inode_used = NULL;
  }
}

/* Read the bitmap and scan the inode table; nothing is written. */
/* Free blocks from first to the end of the file system. */
static uint32_t count_free(uint32_t first) {
  uint32_t count = 0;
  uint32_t block = first;

  while (block < sb.total_blocks && block % 8U != 0U) {
    count += !block_in_use(block++);
  }
  while (sb.total_blocks - block >= 8U) {
    uint8_t used = bitmap[block / 8U];

    for (; used != 0U; used &= (uint8_t)(used - 1U)) {
      count--; /* one bit set: one block in use */
    }
    count += 8U;
    block += 8U;
  }
  while (block < sb.total_blocks) {
    count += !block_in_use(block++);
  }
  return count;
}

static const char *gemfs_load(int device) {
  gemfs_inode_t root;
  uint32_t blocks = sb.bitmap_blocks + sb.bitmap2_blocks;

  bitmap = (uint8_t *)kalloc(blocks * GEMFS_BLOCK_SIZE);
  inode_used = (uint8_t *)kalloc(sb.inode_count / 8U);
  if (bitmap == NULL || inode_used == NULL) {
    return "no memory for the bitmap";
  }
  fs_device = device; /* for dev_read; the disk is still read-only */
  for (uint32_t i = 0; i < blocks; ++i) {
    uint32_t block = i < sb.bitmap_blocks
                         ? sb.bitmap_start + i
                         : sb.bitmap2_start + (i - sb.bitmap_blocks);

    if (block_read(block, bitmap + i * GEMFS_BLOCK_SIZE) != GEMFS_OK) {
      return "cannot read the bitmap";
    }
  }
  for (uint32_t block = 0; block < sb.data_start; ++block) {
    if (!block_in_use(block)) {
      return "bitmap marks metadata free";
    }
  }
  for (uint32_t i = 0; i < sb.bitmap2_blocks; ++i) {
    if (!block_in_use(sb.bitmap2_start + i)) {
      return "bitmap marks its own blocks free";
    }
  }
  free_blocks = count_free(sb.data_start);

  memset(inode_used, 0, sb.inode_count / 8U);
  free_inodes = 0;
  for (uint32_t i = 0; i < sb.inode_blocks; ++i) {
    if (block_read(sb.inode_start + i, data_buf) != GEMFS_OK) {
      return "cannot read the inode table";
    }
    for (uint32_t j = 0; j < INODES_PER_BLOCK; ++j) {
      uint32_t number = i * INODES_PER_BLOCK + j;
      const gemfs_inode_t *inode =
          (const gemfs_inode_t *)(data_buf + j * INODE_SIZE);

      if (number == 0) {
        continue; /* never used */
      }
      if (inode->type > GEMFS_TYPE_DIR) {
        return "bad inode type";
      }
      if (inode->type != TYPE_FREE) {
        inode_used[number / 8U] |= (uint8_t)(1U << (number % 8U));
      } else {
        free_inodes++;
      }
    }
  }
  if (inode_read(ROOT, &root) != GEMFS_OK || root.type != GEMFS_TYPE_DIR) {
    return "no root directory";
  }
  return NULL;
}

/* -- reclaiming ---------------------------------------------------------------- */

/*
 * A crash in the middle of a write or a delete leaves blocks and inodes that
 * are marked used but that no directory leads to (docs/GEMFS.md, "Update
 * order"). At mount the kernel walks the tree from the root and frees them.
 * It frees nothing if anything on the way is not as the update order leaves
 * it: an inode, a directory or an indirect block it cannot read, a bad
 * pointer or entry, an entry for a free inode, an inode in two entries, a
 * block in two inodes or a block of the tree marked free. It cannot tell
 * then what belongs to whom; tools/mkgemfs check shows what is wrong.
 */
typedef struct {
  uint8_t *reached;  /* inodes found in the tree, one bit each */
  uint8_t *owned;    /* blocks of those inodes, one bit each */
  uint32_t *pending; /* inodes found but not looked at yet */
  uint32_t count;
} walk_t;

static int bit_get(const uint8_t *bits, uint32_t n) {
  return (bits[n / 8U] >> (n % 8U)) & 1U;
}

static void bit_set(uint8_t *bits, uint32_t n) {
  bits[n / 8U] |= (uint8_t)(1U << (n % 8U));
}

static const char *walk_own(walk_t *walk, uint32_t block) {
  if (bit_get(walk->owned, block)) {
    return "a block in two inodes";
  }
  if (!block_in_use(block)) {
    return "a block of the tree is marked free";
  }
  bit_set(walk->owned, block);
  return NULL;
}

/* The entries of the directory block in dir_buf. */
static const char *walk_entries(walk_t *walk) {
  for (uint32_t slot = 0; slot < ENTRIES_PER_BLOCK; ++slot) {
    const gemfs_dirent_t *entry =
        (const gemfs_dirent_t *)(dir_buf + slot * ENTRY_SIZE);

    if (entry->inode == 0) {
      continue;
    }
    if (!inode_ok(entry->inode) || entry->inode == ROOT) {
      return "a bad directory entry";
    }
    if (!bit_get(inode_used, entry->inode)) {
      return "an entry for a free inode";
    }
    if (bit_get(walk->reached, entry->inode)) {
      return "an inode in two entries";
    }
    bit_set(walk->reached, entry->inode);
    walk->pending[walk->count++] = entry->inode;
  }
  return NULL;
}

static const char *walk_problem;

static int walk_own_pointer(uint32_t block, void *ctx) {
  if (!data_block_ok(block)) {
    walk_problem = "a bad block pointer";
  } else {
    walk_problem = walk_own((walk_t *)ctx, block);
  }
  return walk_problem != NULL;
}

/* Own the blocks of an inode; a directory adds its entries to pending. */
static const char *walk_inode(walk_t *walk, uint32_t number) {
  gemfs_inode_t inode;
  uint32_t blocks;

  if (inode_read(number, &inode) != GEMFS_OK) {
    return "cannot read an inode";
  }
  blocks = inode_block_count(&inode);
  if (blocks > (inode.type == GEMFS_TYPE_DIR ? DIRECT : MAX_FILE_BLOCKS)) {
    return "an inode too big";
  }
  if (inode.type == GEMFS_TYPE_FILE && sb.version == GEMFS_V3 &&
      blocks > DOUBLE_START) {
    return "a v3 inode with a double-indirect block";
  }
  for (uint32_t i = 0; i < blocks; ++i) {
    const char *problem;
    uint32_t block;
    int result = inode_map(&inode, i, &block);

    if (result != GEMFS_OK) {
      return result == GEMFS_ERR_IO ? "cannot read an indirect block"
                                    : "a bad block pointer";
    }
    problem = walk_own(walk, block);
    if (problem == NULL && inode.type == GEMFS_TYPE_DIR) {
      problem = block_read(block, dir_buf) == GEMFS_OK
                    ? walk_entries(walk)
                    : "cannot read a directory";
    }
    if (problem != NULL) {
      return problem;
    }
  }
  walk_problem = NULL;
  if (inode_pointer_blocks(&inode, walk_own_pointer, walk) != 0 &&
      walk_problem == NULL) {
    walk_problem = "cannot read an indirect block";
  }
  return walk_problem;
}

static const char *walk_tree(walk_t *walk) {
  const char *problem = NULL;

  bit_set(walk->reached, ROOT);
  walk->pending[walk->count++] = ROOT;
  while (problem == NULL && walk->count > 0) {
    problem = walk_inode(walk, walk->pending[--walk->count]);
  }
  return problem;
}

/* Free what the tree does not own; the caller checked the whole tree. */
static const char *reclaim_unowned(const walk_t *walk, uint32_t *blocks,
                                   uint32_t *inodes) {
  gemfs_inode_t empty;

  memset(&empty, 0, sizeof(empty));
  for (uint32_t number = ROOT + 1U; number < sb.inode_count; ++number) {
    if (bit_get(inode_used, number) && !bit_get(walk->reached, number)) {
      if (inode_write(number, &empty) != GEMFS_OK) {
        return "cannot write an inode";
      }
      inode_release(number);
      (*inodes)++;
    }
  }
  for (uint32_t block = sb.data_start; block < sb.total_blocks; ++block) {
    if (block_in_use(block) && !bit_get(walk->owned, block)) {
      block_release(block);
      (*blocks)++;
    }
  }
  return bitmap_sync() == GEMFS_OK ? NULL : "cannot write the bitmap";
}

static int gemfs_reclaim(void) {
  uint32_t owned_bytes = (sb.bitmap_blocks + sb.bitmap2_blocks) * GEMFS_BLOCK_SIZE;
  uint32_t blocks = 0;
  uint32_t inodes = 0;
  const char *problem = NULL;
  walk_t walk;

  walk.reached = (uint8_t *)kalloc(sb.inode_count / 8U);
  walk.owned = (uint8_t *)kalloc(owned_bytes);
  walk.pending = (uint32_t *)kalloc(sb.inode_count * sizeof(uint32_t));
  walk.count = 0;
  if (walk.reached == NULL || walk.owned == NULL || walk.pending == NULL) {
    problem = "no memory to check the tree";
  } else {
    memset(walk.reached, 0, sb.inode_count / 8U);
    memset(walk.owned, 0, owned_bytes);
    for (uint32_t i = 0; i < sb.bitmap2_blocks; ++i) {
      bit_set(walk.owned, sb.bitmap2_start + i); /* the bitmap's own */
    }
    problem = walk_tree(&walk);
    if (problem == NULL) {
      problem = reclaim_unowned(&walk, &blocks, &inodes);
    }
  }
  if (walk.reached != NULL) {
    kfree(walk.reached);
  }
  if (walk.owned != NULL) {
    kfree(walk.owned);
  }
  if (walk.pending != NULL) {
    kfree(walk.pending);
  }

  if (blocks != 0 || inodes != 0) {
    serial_print("[GemFS] Reclaimed ");
    serial_print_dec(blocks);
    serial_print(" blocks and ");
    serial_print_dec(inodes);
    serial_print(" inodes that no file or directory used\n");
  }
  if (problem != NULL) {
    serial_print(blocks != 0 || inodes != 0 ? "[GemFS] Reclaiming stopped: "
                                            : "[GemFS] Nothing reclaimed: ");
    serial_print(problem);
    serial_print(" (tools/mkgemfs check shows more)\n");
  } else if (blocks == 0 && inodes == 0) {
    serial_print("[GemFS] Nothing to reclaim: every used block and inode "
                 "belongs to a file or directory\n");
  }
  return problem == NULL;
}

/* Where GemFS is on a disk: from sector 0 (a disk made with mkgemfs format)
 * or in an MBR partition of type 0x7F (the system disk). Leaves the
 * superblock in sb. */
static const char *gemfs_find(int device, const ata_device_t *dev) {
  const uint8_t *entry = sector_buf + MBR_PARTITION_TABLE;

  fs_base = 0;
  fs_sectors = dev->sectors;
  if (ata_read(device, 0, 1, sector_buf) != ATA_OK) {
    return "cannot read the first sector";
  }
  if (memcmp(sector_buf, gemfs_magic, sizeof(gemfs_magic)) == 0) {
    memcpy(&sb, sector_buf, sizeof(sb));
    return NULL;
  }
  if (sector_buf[510] != 0x55U || sector_buf[511] != 0xAAU) {
    return "no GemFS signature";
  }
  for (int i = 0; i < 4; ++i, entry += 16) {
    uint32_t start;
    uint32_t count;

    if (entry[4] != MBR_PARTITION_TYPE_GEMFS) {
      continue;
    }
    memcpy(&start, entry + 8, sizeof(start));
    memcpy(&count, entry + 12, sizeof(count));
    if (start == 0U || start >= dev->sectors ||
        count > dev->sectors - start) {
      return "the GemFS partition is outside the disk";
    }
    fs_base = start;
    fs_sectors = count;
    if (ata_read(device, fs_base, 1, sector_buf) != ATA_OK) {
      return "cannot read the superblock";
    }
    memcpy(&sb, sector_buf, sizeof(sb));
    return NULL;
  }
  return "no GemFS partition";
}

/*
 * A file system that has room after it on its disk grows into it at mount:
 * a disk moved to a bigger one, or installed before GemOS used whole disks.
 * Room is up to the end of the disk, or to the next partition, at most
 * MAX_FS_BLOCKS. The bitmap after the superblock keeps its size; blocks
 * past what it covers get bitmap blocks of their own (v4: bitmap2) at the
 * start of the new room, and an older bitmap2 moves there with them.
 *
 * Order: the partition (bigger than the file system is harmless), the
 * whole new bitmap where it goes (bits past the old end mean nothing to
 * the old file system), then the superblock, which switches. A crash in
 * between leaves the old file system as it was; one after it at worst an
 * old bitmap2 marked used, which the next mount reclaims.
 */
static void gemfs_grow(const ata_device_t *dev) {
  uint8_t mbr[SECTOR_SIZE];
  uint64_t limit = dev->sectors;
  uint8_t *entry = NULL;
  uint8_t *grown;
  uint32_t old_total = sb.total_blocks;
  uint32_t old_blocks = sb.bitmap_blocks + sb.bitmap2_blocks;
  uint32_t old2_start = sb.bitmap2_start;
  uint32_t old2_blocks = sb.bitmap2_blocks;
  uint32_t covered = sb.bitmap_blocks * BITS_PER_BLOCK;
  uint32_t new_total;
  uint32_t need2;
  uint32_t new2_start;
  uint32_t blocks;
  int result = GEMFS_OK;

  if (fs_base != 0U) {
    if (ata_read(fs_device, 0, 1, mbr) != ATA_OK) {
      return;
    }
    for (int i = 0; i < 4; ++i) {
      uint8_t *e = mbr + MBR_PARTITION_TABLE + i * 16;
      uint32_t start;

      memcpy(&start, e + 8, sizeof(start));
      if (e[4] == MBR_PARTITION_TYPE_GEMFS && start == fs_base) {
        entry = e;
      } else if (e[4] != 0U && start > fs_base && start < limit) {
        limit = start; /* up to the next partition */
      }
    }
    if (entry == NULL) {
      return;
    }
  }
  if (limit <= fs_base) {
    return;
  }
  new_total = (uint32_t)((limit - fs_base) / SECTORS_PER_BLOCK > MAX_FS_BLOCKS
                             ? MAX_FS_BLOCKS
                             : (limit - fs_base) / SECTORS_PER_BLOCK);
  if (new_total < old_total + 256U) {
    return; /* less than 1 MB more */
  }
  need2 = new_total > covered ? bitmap_blocks_for(new_total - covered) : 0U;
  new2_start = need2 == old2_blocks ? old2_start : (need2 != 0U ? old_total : 0U);
  if (need2 > new_total - old_total) {
    return;
  }
  blocks = sb.bitmap_blocks + need2;
  grown = (uint8_t *)kalloc(blocks * GEMFS_BLOCK_SIZE);
  if (grown == NULL) {
    serial_print("[GemFS] Not grown: no memory for a bigger bitmap\n");
    return;
  }
  memset(grown, 0, blocks * GEMFS_BLOCK_SIZE);
  memcpy(grown, bitmap, old_blocks * GEMFS_BLOCK_SIZE < blocks * GEMFS_BLOCK_SIZE
                            ? old_blocks * GEMFS_BLOCK_SIZE
                            : blocks * GEMFS_BLOCK_SIZE);
  if (need2 != old2_blocks) {
    for (uint32_t i = 0; i < need2; ++i) {
      uint32_t block = new2_start + i;

      grown[block / 8U] |= (uint8_t)(1U << (block % 8U));
    }
  }

  /* 1. the partition */
  if (entry != NULL) {
    uint32_t count = new_total * SECTORS_PER_BLOCK;

    memcpy(entry + 12, &count, sizeof(count));
    if (ata_write(fs_device, 0, 1, mbr) != ATA_OK) {
      kfree(grown);
      return;
    }
  }
  /* 2. the bitmap, where it is after the switch */
  for (uint32_t i = 0; i < blocks && result == GEMFS_OK; ++i) {
    uint32_t block = i < sb.bitmap_blocks ? sb.bitmap_start + i
                                          : new2_start + (i - sb.bitmap_blocks);

    result = dev_write(block * SECTORS_PER_BLOCK, SECTORS_PER_BLOCK,
                       grown + i * GEMFS_BLOCK_SIZE);
  }
  /* 3. the superblock */
  if (result == GEMFS_OK) {
    sb.total_blocks = new_total;
    sb.bitmap2_start = new2_start;
    sb.bitmap2_blocks = need2;
    if (need2 != 0U) {
      sb.version = GEMFS_V4;
    }
    result = super_write();
  }
  if (result != GEMFS_OK) {
    /* the old file system is still the one on the disk */
    sb.total_blocks = old_total;
    sb.bitmap2_start = old2_start;
    sb.bitmap2_blocks = old2_blocks;
    kfree(grown);
    serial_print("[GemFS] Not grown: the disk failed\n");
    return;
  }
  kfree(bitmap);
  bitmap = grown;
  if (need2 != old2_blocks) {
    for (uint32_t i = 0; i < old2_blocks; ++i) {
      block_mark(old2_start + i, 0); /* the old bitmap2 */
    }
    (void)bitmap_sync();
  }
  free_blocks = count_free(sb.data_start);
  serial_print("[GemFS] Grew from ");
  serial_print_dec(old_total / 256U);
  serial_print(" MB to ");
  serial_print_dec(new_total / 256U);
  serial_print(" MB: the disk had room after the file system\n");
}

void gemfs_init(void) {
  ata_init();

  for (int device = 0; device < ATA_MAX_DEVICES && fs_device < 0; ++device) {
    const ata_device_t *dev = ata_get_device(device);
    const char *problem;

    if (dev == NULL) {
      continue;
    }
    problem = gemfs_find(device, dev);
    if (problem == NULL) {
      problem = gemfs_check_super(&sb, fs_sectors);
    }
    if (problem == NULL) {
      problem = gemfs_load(device);
    }
    if (problem != NULL) {
      fs_device = -1;
      gemfs_unmount_memory();
      serial_print("[GemFS] ");
      serial_print(dev->model);
      serial_print(": ");
      serial_print(problem);
      serial_print(", not mounted\n");
      continue;
    }

    alloc_hint = 0;
    map_forget(&map);
    ata_allow_writes(device); /* the only disk the kernel may change */
    serial_print("[GemFS] Mounted GemFS v");
    serial_print_dec(sb.version);
    serial_print(" on ");
    serial_print(dev->model);
    if (fs_base != 0U) {
      serial_print(" (partition from sector ");
      serial_print_dec(fs_base);
      serial_print(")");
    }
    serial_print(": ");
    serial_print_dec(sb.total_blocks * 4U);
    serial_print(" KB, ");
    serial_print_dec(free_blocks * 4U);
    serial_print(" KB and ");
    serial_print_dec(free_inodes);
    serial_print(" inodes free\n");
    boot_verified = gemfs_reclaim();
    if (boot_verified) {
      gemfs_grow(dev);
    }
  }

  if (fs_device < 0) {
    serial_print("[GemFS] No GemFS disk: running without a file system\n");
  }
}

int gemfs_available(void) { return fs_device >= 0; }

int gemfs_device(void) { return fs_device; }

int gemfs_boot_verified(void) { return boot_verified; }

int gemfs_space(uint32_t *total_kib, uint32_t *free_kib) {
  if (fs_device < 0) {
    return 0;
  }
  *total_kib = sb.total_blocks * 4U;
  *free_kib = free_blocks * 4U;
  return 1;
}

/*
 * A fresh GemFS for the installer (kernel/setup/setup.c), the same layout
 * tools/mkgemfs format makes: superblock, bitmap with the metadata blocks
 * used, inode table with only the root directory. The only place the
 * kernel formats; never while a file system is mounted, and only on a
 * disk the installer was told to use (it allows writes to it first).
 */
int gemfs_format(int device, uint32_t base, uint32_t sectors,
                 const char *label) {
  uint32_t total = sectors / SECTORS_PER_BLOCK;
  uint32_t inodes;
  uint32_t bitmap_blocks;
  uint32_t inode_blocks;
  uint32_t data_start;
  gemfs_super_t *super = (gemfs_super_t *)data_buf;
  int result = fs_lock();

  if (result != GEMFS_OK) {
    return result;
  }
  if (fs_device >= 0) {
    fs_unlock();
    return GEMFS_ERR_EXIST; /* never under a mounted file system */
  }
  if (total > MAX_FS_BLOCKS) {
    total = MAX_FS_BLOCKS;
  }
  inodes = total / 4U;
  inodes = inodes < MIN_INODES ? MIN_INODES : inodes;
  inodes = inodes > MAX_INODES ? MAX_INODES : inodes;
  inodes -= inodes % INODES_PER_BLOCK;
  bitmap_blocks = (total + BITS_PER_BLOCK - 1U) / BITS_PER_BLOCK;
  inode_blocks = inodes / INODES_PER_BLOCK;
  data_start = 1U + bitmap_blocks + inode_blocks;
  if (total < data_start + 16U) {
    fs_unlock();
    return GEMFS_ERR_NOSPC;
  }

  memset(data_buf, 0, sizeof(data_buf));
  memcpy(super->magic, gemfs_magic, sizeof(gemfs_magic));
  super->version = GEMFS_V4;
  super->block_size = GEMFS_BLOCK_SIZE;
  super->total_blocks = total;
  super->bitmap_start = 1U;
  super->bitmap_blocks = bitmap_blocks;
  super->inode_start = 1U + bitmap_blocks;
  super->inode_blocks = inode_blocks;
  super->inode_count = inodes;
  super->data_start = data_start;
  super->root_inode = ROOT;
  for (size_t i = 0; label[i] != '\0' && i < sizeof(super->label); ++i) {
    super->label[i] = label[i];
  }
  super->checksum = crc32(super, offsetof(gemfs_super_t, checksum));
  result = ata_write(device, base, SECTORS_PER_BLOCK, data_buf);

  /* bitmap: the superblock, the bitmap and the inode table are in use */
  for (uint32_t i = 0; i < bitmap_blocks && result == ATA_OK; ++i) {
    memset(data_buf, 0, sizeof(data_buf));
    for (uint32_t bit = 0; bit < BITS_PER_BLOCK; ++bit) {
      uint32_t block = i * BITS_PER_BLOCK + bit;
      if (block < data_start) {
        data_buf[bit / 8U] |= (uint8_t)(1U << (bit % 8U));
      }
    }
    result = ata_write(device, base + (1U + i) * SECTORS_PER_BLOCK,
                       SECTORS_PER_BLOCK, data_buf);
  }

  /* inode table: only the root directory, empty */
  for (uint32_t i = 0; i < inode_blocks && result == ATA_OK; ++i) {
    memset(data_buf, 0, sizeof(data_buf));
    if (i == ROOT / INODES_PER_BLOCK) {
      gemfs_inode_t *root =
          (gemfs_inode_t *)data_buf + ROOT % INODES_PER_BLOCK;
      root->type = GEMFS_TYPE_DIR;
      root->parent = ROOT;
    }
    result = ata_write(device,
                       base + (1U + bitmap_blocks + i) * SECTORS_PER_BLOCK,
                       SECTORS_PER_BLOCK, data_buf);
    if (result == ATA_OK && scheduler_kill_pending()) {
      fs_unlock();
      return GEMFS_ERR_STOPPED;
    }
    fs_pause();
  }
  fs_unlock();
  return result == ATA_OK ? GEMFS_OK : GEMFS_ERR_IO;
}

/*
 * A new kernel for the next boot (a system package, kernel/pkg/package.c):
 * written to the boot area of the disk GemFS is on, sectors
 * BOOT_KERNEL_LBA.. up to the partition. Only a system disk has one: GemFS
 * in a partition, and a kernel header already where stage 2 reads it. The
 * first sector, with the header, goes last. There is only one copy: a
 * write that stops half way leaves a disk that does not start.
 */
int gemfs_write_boot_kernel(const uint8_t *image, uint32_t size) {
  uint32_t sectors = (size + SECTOR_SIZE - 1U) / SECTOR_SIZE;
  uint32_t done = 1;
  int result = fs_lock();

  if (result != GEMFS_OK) {
    return result;
  }
  if (fs_device < 0) {
    result = GEMFS_ERR_NOFS;
  } else if (fs_base < BOOT_AREA_SECTORS) {
    result = GEMFS_ERR_NOBOOT;
  } else if (sectors == 0U || sectors > BOOT_KERNEL_MAX_SECTORS) {
    result = GEMFS_ERR_TOOBIG;
  } else if (ata_read(fs_device, BOOT_KERNEL_LBA, 1, sector_buf) != ATA_OK) {
    result = GEMFS_ERR_IO;
  } else if (memcmp(sector_buf + KERNEL_HEADER_MAGIC_OFFSET, "GEMK", 4) != 0) {
    result = GEMFS_ERR_NOBOOT; /* not a disk GemOS starts from */
  }
  while (result == GEMFS_OK && done < sectors) {
    uint32_t full = size / SECTOR_SIZE; /* sectors the image fills */
    uint32_t count = (done < full ? full : sectors) - done;
    uint32_t offset = done * SECTOR_SIZE;

    if (count > 64U) {
      count = 64U;
    }
    if (done >= full) {
      /* the last sector, partly filled: pad it with zeros */
      memset(sector_buf, 0, sizeof(sector_buf));
      memcpy(sector_buf, image + offset, size - offset);
      count = 1;
      result = ata_write(fs_device, BOOT_KERNEL_LBA + done, 1, sector_buf);
    } else {
      result = ata_write(fs_device, BOOT_KERNEL_LBA + done, count,
                         image + offset);
    }
    result = result == ATA_OK ? GEMFS_OK : GEMFS_ERR_IO;
    done += count;
    if (result == GEMFS_OK && scheduler_kill_pending()) {
      result = GEMFS_ERR_STOPPED;
    }
    fs_pause();
  }
  if (result == GEMFS_OK) {
    memset(sector_buf, 0, sizeof(sector_buf));
    memcpy(sector_buf, image, size < SECTOR_SIZE ? size : SECTOR_SIZE);
    result = ata_write(fs_device, BOOT_KERNEL_LBA, 1, sector_buf) == ATA_OK
                 ? GEMFS_OK
                 : GEMFS_ERR_IO;
  }
  fs_unlock();
  return result;
}

/* Sector 0 of a disk that GemOS made, of any version: stage 1 says so. */
static int is_boot_sector(const uint8_t *sector) {
  static const char text[] = "GemOS Boot";
  const uint32_t length = sizeof(text) - 1U;

  if (sector[SECTOR_SIZE - 2U] != 0x55U || sector[SECTOR_SIZE - 1U] != 0xAAU) {
    return 0;
  }
  for (uint32_t i = 0; i + length <= BOOT_STAGE1_SIZE; ++i) {
    if (memcmp(sector + i, text, length) == 0) {
      return 1;
    }
  }
  return 0;
}

static int is_stage2_home(uint32_t lba) {
  return lba == BOOT_STAGE2_FIRST_LBA || lba == BOOT_STAGE2_SECOND_LBA;
}

/* Sector 0, whose old contents are in sector_buf, with this stage 1 and a
 * record that names stage 2 and the one before it. work: two sectors. */
static int write_boot_sector(const uint8_t *stage1, uint32_t stage2_lba,
                             uint32_t previous_lba, uint8_t *work) {
  boot_loader_record_t record;

  memcpy(record.magic, BOOT_LOADER_RECORD_MAGIC, sizeof(record.magic));
  record.stage2_lba = stage2_lba;
  record.previous_lba = previous_lba;
  memcpy(work, sector_buf, SECTOR_SIZE);
  memcpy(work, stage1, BOOT_STAGE1_SIZE);
  memcpy(work + BOOT_LOADER_RECORD, &record, sizeof(record));
  if (ata_write(fs_device, 0, 1, work) == ATA_OK &&
      ata_read(fs_device, 0, 1, work + SECTOR_SIZE) == ATA_OK &&
      memcmp(work, work + SECTOR_SIZE, SECTOR_SIZE) == 0) {
    return GEMFS_OK;
  }
  (void)ata_write(fs_device, 0, 1, sector_buf);
  return GEMFS_ERR_IO;
}

/*
 * A system package brings only a kernel, so the kernel carries its loader
 * along and puts it on the disk itself. Stage 2 goes into the home that
 * this start did not use (kernel/include/boot_layout.h) and is read back;
 * then one write, of sector 0, switches to it. Before that write the disk
 * starts as it did, and after it stage 1 still knows the stage 2 that
 * started this kernel, which is proof that it works on this machine.
 */
int gemfs_update_boot_loader(const uint8_t *stage1, const uint8_t *stage2,
                             uint32_t running) {
  const uint32_t size = BOOT_STAGE2_SECTORS * SECTOR_SIZE;
  boot_loader_record_t record;
  uint32_t target;
  uint8_t *work;
  int result = fs_lock();

  if (result != GEMFS_OK) {
    return result;
  }
  work = (uint8_t *)kalloc(size);
  if (fs_device < 0) {
    result = GEMFS_ERR_NOFS;
  } else if (fs_base < BOOT_AREA_SECTORS) {
    result = GEMFS_ERR_NOBOOT;
  } else if (work == NULL) {
    result = GEMFS_ERR_NOSPC;
  } else if (ata_read(fs_device, 0, 1, sector_buf) != ATA_OK) {
    result = GEMFS_ERR_IO;
  } else if (!is_boot_sector(sector_buf)) {
    result = GEMFS_ERR_NOBOOT; /* another system starts this disk */
  }
  if (result != GEMFS_OK) {
    goto done;
  }
  memcpy(&record, sector_buf + BOOT_LOADER_RECORD, sizeof(record));
  if (memcmp(record.magic, BOOT_LOADER_RECORD_MAGIC, sizeof(record.magic)) !=
      0) {
    record.stage2_lba = BOOT_STAGE2_FIRST_LBA; /* before GemOS 1.1.1 */
    record.previous_lba = BOOT_STAGE2_FIRST_LBA;
  } else if (!is_stage2_home(record.stage2_lba) ||
             !is_stage2_home(record.previous_lba)) {
    result = GEMFS_ERR_NOBOOT; /* a layout this kernel does not know */
    goto done;
  }
  if (memcmp(sector_buf, stage1, BOOT_LOADER_RECORD) == 0 &&
      ata_read(fs_device, record.stage2_lba, BOOT_STAGE2_SECTORS, work) ==
          ATA_OK &&
      memcmp(work, stage2, size) == 0) {
    goto done; /* this loader is there already */
  }

  if (running != record.stage2_lba && running != record.previous_lba) {
    /* a loader that does not say where it was is older than the record */
    running = record.previous_lba;
  }
  target = running == BOOT_STAGE2_FIRST_LBA ? BOOT_STAGE2_SECOND_LBA
                                            : BOOT_STAGE2_FIRST_LBA;
  if (target == record.stage2_lba) {
    /* started from the previous one: until the new one is written, that
     * is what starts, not a stage 2 that is half new */
    result = write_boot_sector(stage1, running, running, work);
  }
  if (result == GEMFS_OK &&
      (ata_write(fs_device, target, BOOT_STAGE2_SECTORS, stage2) != ATA_OK ||
       ata_read(fs_device, target, BOOT_STAGE2_SECTORS, work) != ATA_OK ||
       memcmp(work, stage2, size) != 0)) {
    result = GEMFS_ERR_IO;
  }
  if (result == GEMFS_OK) {
    result = write_boot_sector(stage1, target, running, work);
  }
  if (result == GEMFS_OK) {
    result = (int)target;
  }
done:
  if (work != NULL) {
    kfree(work);
  }
  fs_unlock();
  return result;
}

void gemfs_shutdown(void) {
  /* Waits for a call in progress, then never gives the lock back. Every
   * disk write ends with FLUSH CACHE (drivers/ata.c), so the disk then
   * holds everything written. */
  if (fs_lock() == GEMFS_OK && fs_device >= 0) {
    serial_print("[GemFS] Stopped: no more writes\n");
  }
}

uint32_t gemfs_generation(void) { return generation; }

/* -- files ------------------------------------------------------------------- */

static int stat_path(const char *path, gemfs_stat_t *stat) {
  gemfs_inode_t inode;
  uint32_t number;
  int result;

  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  map_forget(&map);
  result = path_walk(path, 0, &number, NULL);
  if (result == GEMFS_OK) {
    result = inode_read(number, &inode);
  }
  if (result != GEMFS_OK) {
    return result;
  }
  if (inode.type != GEMFS_TYPE_FILE && inode.type != GEMFS_TYPE_DIR) {
    return GEMFS_ERR_CORRUPT;
  }
  stat->inode = number;
  stat->type = inode.type;
  stat->flags = inode.flags;
  stat->size = inode.size;
  stat->version = inode.version;
  return GEMFS_OK;
}

int gemfs_stat(const char *path, gemfs_stat_t *stat) {
  int result = fs_lock();

  if (result == GEMFS_OK) {
    result = stat_path(path, stat);
    fs_unlock();
  }
  return result;
}

static int read_inode(uint32_t number, uint32_t offset, void *buf,
                      uint32_t len) {
  gemfs_inode_t inode;
  uint8_t *out = (uint8_t *)buf;
  uint32_t done = 0;
  int result;

  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  map_forget(&map);
  result = inode_read(number, &inode);
  if (result != GEMFS_OK) {
    return result;
  }
  if (inode.type != GEMFS_TYPE_FILE) {
    return inode.type == GEMFS_TYPE_DIR ? GEMFS_ERR_ISDIR : GEMFS_ERR_NOENT;
  }
  if (inode.size > GEMFS_MAX_FILE_SIZE) {
    return GEMFS_ERR_CORRUPT;
  }
  if (offset >= inode.size) {
    return 0;
  }
  if (len > inode.size - offset) {
    len = inode.size - offset;
  }
  while (done < len) {
    uint32_t position = offset + done;
    uint32_t within = position % GEMFS_BLOCK_SIZE;
    uint32_t chunk = GEMFS_BLOCK_SIZE - within;
    uint32_t block;

    if (chunk > len - done) {
      chunk = len - done;
    }
    if (done > 0) {
      fs_pause();
    }
    result = inode_map(&inode, position / GEMFS_BLOCK_SIZE, &block);
    if (result == GEMFS_OK) {
      result = block_read(block, data_buf);
    }
    if (result != GEMFS_OK) {
      return result;
    }
    memcpy(out + done, data_buf + within, chunk);
    done += chunk;
  }
  return (int)len;
}

int gemfs_read(uint32_t number, uint32_t offset, void *buf, uint32_t len) {
  int result = fs_lock();

  if (result == GEMFS_OK) {
    result = read_inode(number, offset, buf, len);
    fs_unlock();
  }
  return result;
}

static int read_file(const char *path, uint32_t limit, gemfs_sink_t sink,
                     void *ctx) {
  gemfs_inode_t inode;
  uint32_t number;
  uint32_t length;
  int result;

  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  map_forget(&map);
  result = path_walk(path, 0, &number, NULL);
  if (result == GEMFS_OK) {
    result = inode_read(number, &inode);
  }
  if (result != GEMFS_OK) {
    return result;
  }
  if (inode.type != GEMFS_TYPE_FILE) {
    return inode.type == GEMFS_TYPE_DIR ? GEMFS_ERR_ISDIR : GEMFS_ERR_CORRUPT;
  }
  if (inode.size > GEMFS_MAX_FILE_SIZE) {
    return GEMFS_ERR_CORRUPT;
  }
  length = inode.size < limit ? inode.size : limit;
  for (uint32_t done = 0; done < length;) {
    uint32_t chunk = length - done < GEMFS_BLOCK_SIZE ? length - done
                                                      : GEMFS_BLOCK_SIZE;
    uint32_t block;

    if (done > 0) {
      fs_pause();
    }
    result = inode_map(&inode, done / GEMFS_BLOCK_SIZE, &block);
    if (result == GEMFS_OK) {
      result = block_read(block, data_buf);
    }
    if (result != GEMFS_OK) {
      return result;
    }
    if (sink(ctx, done, data_buf, chunk) != 0) {
      return GEMFS_ERR_SOURCE;
    }
    done += chunk;
  }
  return (int)length;
}

static int read_part(const char *path, uint32_t offset, uint32_t len,
                     gemfs_sink_t sink, void *ctx) {
  gemfs_inode_t inode;
  uint32_t number;
  uint32_t done = 0;
  int result;

  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  map_forget(&map);
  result = path_walk(path, 0, &number, NULL);
  if (result == GEMFS_OK) {
    result = inode_read(number, &inode);
  }
  if (result != GEMFS_OK) {
    return result;
  }
  if (inode.type != GEMFS_TYPE_FILE) {
    return inode.type == GEMFS_TYPE_DIR ? GEMFS_ERR_ISDIR : GEMFS_ERR_CORRUPT;
  }
  if (inode.size > GEMFS_MAX_FILE_SIZE) {
    return GEMFS_ERR_CORRUPT;
  }
  if (offset >= inode.size) {
    return 0;
  }
  if (len > inode.size - offset) {
    len = inode.size - offset;
  }
  if (len > (uint32_t)GEMFS_MAX_FILE_SIZE) {
    len = GEMFS_MAX_FILE_SIZE;
  }
  while (done < len) {
    uint32_t position = offset + done;
    uint32_t within = position % GEMFS_BLOCK_SIZE;
    uint32_t chunk = GEMFS_BLOCK_SIZE - within;
    uint32_t block;

    if (chunk > len - done) {
      chunk = len - done;
    }
    if (done > 0) {
      fs_pause();
    }
    result = inode_map(&inode, position / GEMFS_BLOCK_SIZE, &block);
    if (result == GEMFS_OK) {
      result = block_read(block, data_buf);
    }
    if (result != GEMFS_OK) {
      return result;
    }
    if (sink(ctx, done, data_buf + within, chunk) != 0) {
      return GEMFS_ERR_SOURCE;
    }
    done += chunk;
  }
  return (int)len;
}

int gemfs_read_part(const char *path, uint32_t offset, uint32_t len,
                    gemfs_sink_t sink, void *ctx) {
  int result = fs_lock();

  if (result == GEMFS_OK) {
    result = read_part(path, offset, len, sink, ctx);
    fs_unlock();
  }
  return result;
}

int gemfs_read_file(const char *path, uint32_t limit, gemfs_sink_t sink,
                    void *ctx) {
  int result = fs_lock();

  if (result == GEMFS_OK) {
    result = read_file(path, limit, sink, ctx);
    fs_unlock();
  }
  return result;
}

static int gemfs_memory_source(void *ctx, uint32_t offset, void *dst,
                               uint32_t len) {
  memcpy(dst, (const uint8_t *)ctx + offset, len);
  return 0;
}

int gemfs_write(const char *path, const void *data, uint32_t size,
                uint32_t flags, uint32_t version) {
  return gemfs_write_from(path, size, gemfs_memory_source, (void *)data, flags,
                          version);
}

/* A program: a name ending in ".ELF", in any case. */
static int name_is_program(const char *name) {
  size_t length = strlen(name);

  return length >= 4 && name[length - 4] == '.' &&
         (name[length - 3] | 0x20) == 'e' && (name[length - 2] | 0x20) == 'l' &&
         (name[length - 1] | 0x20) == 'f';
}

/*
 * Writing a file: new blocks for the data a write changes and for every
 * pointer table that points to a new block (copy on write). The old blocks
 * stay as they are until the inode that points to the new ones is on the
 * disk (the commit); then they are freed. A write that fails before the
 * commit gives back every block it took.
 *
 * build_t follows one write: base is the inode as it was (all zero for new
 * contents), fresh gets the new pointers. Blocks are set in increasing
 * order, so at most one table under the double-indirect block is open.
 */
static uint32_t build_ind[POINTERS]; /* the new indirect block */
static uint32_t build_top[POINTERS]; /* the new double-indirect block */
static uint32_t build_l1[POINTERS];  /* the table under it being filled */

typedef struct {
  const gemfs_inode_t *base;
  uint32_t base_count; /* blocks of base */
  gemfs_inode_t *fresh;
  uint32_t *taken; /* blocks allocated so far */
  uint32_t taken_count;
  uint32_t taken_max;
  int ind_open;   /* build_ind holds the new indirect block */
  int top_open;   /* build_top holds the new double-indirect block */
  int32_t group;  /* the table in build_l1, -1 = none */
  int32_t first_group; /* the first table this write replaced */
} build_t;

static int build_begin(build_t *b, const gemfs_inode_t *base,
                       gemfs_inode_t *fresh, uint32_t blocks) {
  /* data, the tables under the double-indirect block, and 2 more */
  uint32_t most = blocks + blocks / POINTERS + 4U;

  memset(b, 0, sizeof(*b));
  b->base = base;
  b->base_count = inode_block_count(base);
  b->fresh = fresh;
  b->group = -1;
  b->first_group = -1;
  b->taken_max = most;
  b->taken = (uint32_t *)kalloc(most * sizeof(uint32_t));
  return b->taken != NULL ? GEMFS_OK : GEMFS_ERR_NOSPC;
}

static uint32_t build_alloc(build_t *b) {
  uint32_t block;

  if (b->taken_count >= b->taken_max) {
    return 0;
  }
  block = block_alloc();
  if (block != 0U) {
    b->taken[b->taken_count++] = block;
  }
  return block;
}

/* Before the commit: every block the write took goes back. */
static void build_undo(build_t *b) {
  for (uint32_t i = 0; i < b->taken_count; ++i) {
    block_release(b->taken[i]);
  }
  b->taken_count = 0;
  (void)bitmap_sync();
  map_forget(&map);
}

static void build_end(build_t *b) {
  if (b->taken != NULL) {
    kfree(b->taken);
    b->taken = NULL;
  }
}

/* A table of base's, or zeros when base has none there. */
static int build_load(uint32_t block, int exists, uint32_t *table) {
  if (!exists) {
    memset(table, 0, GEMFS_BLOCK_SIZE);
    return GEMFS_OK;
  }
  if (!data_block_ok(block)) {
    return GEMFS_ERR_CORRUPT;
  }
  return block_read(block, table);
}

static int build_close_group(build_t *b) {
  uint32_t block;
  int result;

  if (b->group < 0) {
    return GEMFS_OK;
  }
  block = build_alloc(b);
  if (block == 0U) {
    return GEMFS_ERR_NOSPC;
  }
  result = block_write(block, build_l1);
  if (result == GEMFS_OK) {
    build_top[b->group] = block;
    b->group = -1;
  }
  return result;
}

/* Block `index` of the new contents is at `block`. */
static int build_set(build_t *b, uint32_t index, uint32_t block) {
  uint32_t rest;
  int32_t group;
  int result;

  if (index < DIRECT) {
    b->fresh->direct[index] = block;
    return GEMFS_OK;
  }
  if (index < DOUBLE_START) {
    if (!b->ind_open) {
      result = build_load(b->base->indirect, b->base_count > DIRECT, build_ind);
      if (result != GEMFS_OK) {
        return result;
      }
      b->ind_open = 1;
    }
    build_ind[index - DIRECT] = block;
    return GEMFS_OK;
  }
  rest = index - DOUBLE_START;
  group = (int32_t)(rest / POINTERS);
  if (!b->top_open) {
    result = build_load(b->base->indirect2, b->base_count > DOUBLE_START,
                        build_top);
    if (result != GEMFS_OK) {
      return result;
    }
    b->top_open = 1;
  }
  if (b->group != group) {
    result = build_close_group(b);
    if (result == GEMFS_OK) {
      result = build_load(build_top[group],
                          (uint32_t)group < double_tables(b->base_count),
                          build_l1);
    }
    if (result != GEMFS_OK) {
      return result;
    }
    b->group = group;
    if (b->first_group < 0) {
      b->first_group = group;
    }
  }
  build_l1[rest % POINTERS] = block;
  return GEMFS_OK;
}

/* The open tables to new blocks, and fresh to them. */
static int build_finish(build_t *b) {
  int result = build_close_group(b);
  uint32_t block;

  if (result == GEMFS_OK && b->ind_open) {
    block = build_alloc(b);
    result = block == 0U ? GEMFS_ERR_NOSPC : block_write(block, build_ind);
    b->fresh->indirect = block;
  }
  if (result == GEMFS_OK && b->top_open) {
    block = build_alloc(b);
    result = block == 0U ? GEMFS_ERR_NOSPC : block_write(block, build_top);
    b->fresh->indirect2 = block;
  }
  return result;
}

/* v3 has no double-indirect blocks: the superblock says v4 before the
 * first inode that has one is written. */
static int super_write(void) {
  memset(sector_buf, 0, sizeof(sector_buf));
  sb.checksum = crc32(&sb, offsetof(gemfs_super_t, checksum));
  memcpy(sector_buf, &sb, sizeof(sb));
  return dev_write(0, 1, sector_buf);
}

static int need_v4(const gemfs_inode_t *inode) {
  if (sb.version != GEMFS_V3 || inode_block_count(inode) <= DOUBLE_START) {
    return GEMFS_OK;
  }
  sb.version = GEMFS_V4;
  serial_print("[GemFS] Now GemFS v4: the first file of more than 1036 "
               "blocks\n");
  return super_write();
}

/*
 * Write [offset, offset + len) of the contents of a file whose inode was
 * base (offset at most base's size: no holes) from source, into blocks
 * from b, with fresh getting the new size and pointers. Bytes of base's
 * blocks around the range are kept.
 */
static int build_write(build_t *b, uint32_t offset, uint32_t len,
                       gemfs_source_t source, void *ctx) {
  uint32_t end = offset + len;
  uint32_t first = offset / GEMFS_BLOCK_SIZE;
  uint32_t last = (end - 1U) / GEMFS_BLOCK_SIZE;
  uint32_t size = b->fresh->size;

  for (uint32_t i = first; i <= last; ++i) {
    uint32_t start = i * GEMFS_BLOCK_SIZE;
    uint32_t from = i == first ? offset - start : 0U;
    uint32_t to = i == last ? end - start : GEMFS_BLOCK_SIZE;
    uint32_t block;
    int result;

    if (i > first) {
      fs_pause();
    }
    if (i < b->base_count && (from > 0U || to < GEMFS_BLOCK_SIZE)) {
      result = inode_map(b->base, i, &block); /* bytes around the range */
      if (result == GEMFS_OK) {
        result = block_read(block, data_buf);
      }
      if (result != GEMFS_OK) {
        return result;
      }
    } else {
      memset(data_buf, 0, GEMFS_BLOCK_SIZE);
    }
    if (source(ctx, start + from - offset, data_buf + from, to - from) != 0) {
      return GEMFS_ERR_SOURCE;
    }
    if (size - start < GEMFS_BLOCK_SIZE) {
      memset(data_buf + (size - start), 0, GEMFS_BLOCK_SIZE - (size - start));
    }
    block = build_alloc(b);
    if (block == 0U) {
      return GEMFS_ERR_NOSPC;
    }
    result = block_write(block, data_buf);
    if (result == GEMFS_OK) {
      result = build_set(b, i, block);
    }
    if (result != GEMFS_OK) {
      return result;
    }
  }
  return build_finish(b);
}

/* After the commit: base's blocks that the write replaced. */
static void build_release_replaced(build_t *b, uint32_t first, uint32_t last) {
  uint32_t tables = double_tables(b->base_count);

  for (uint32_t i = first; i <= last && i < b->base_count; ++i) {
    uint32_t block;

    if (inode_map(b->base, i, &block) == GEMFS_OK) {
      block_release(block);
    }
  }
  if (b->ind_open && b->base_count > DIRECT) {
    block_release(b->base->indirect);
  }
  if (b->top_open && tables > 0U &&
      map_load(b->base->indirect2, map.top, &map.top_block) == GEMFS_OK) {
    uint32_t group_last = (last - DOUBLE_START) / POINTERS;

    for (uint32_t g = (uint32_t)b->first_group; g <= group_last && g < tables;
         ++g) {
      block_release(map.top[g]);
    }
    block_release(b->base->indirect2);
  }
}

static int gemfs_write_file(const char *path, uint32_t size,
                            gemfs_source_t source, void *ctx, uint32_t flags,
                            uint32_t version, int user) {
  char name[GEMFS_NAME_MAX + 1];
  gemfs_inode_t fresh;
  gemfs_inode_t old;
  gemfs_inode_t empty;
  build_t build;
  uint32_t parent;
  uint32_t existing;
  uint32_t type = 0;
  uint32_t count;
  uint32_t number;
  int result;

  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  if (size > GEMFS_MAX_FILE_SIZE) {
    return GEMFS_ERR_TOOBIG;
  }
  map_forget(&map);
  result = path_walk(path, 1, &parent, name);
  if (result == GEMFS_OK) {
    result = inode_read(parent, &old);
  }
  if (result == GEMFS_OK) {
    result = dir_find(&old, name, &existing, &type, NULL);
  }
  if (result != GEMFS_OK) {
    return result;
  }
  if (existing == 0 && !gemos_utf8_valid(name, strlen(name))) return GEMFS_ERR_NAME;
  if (existing != 0 && type != GEMFS_TYPE_FILE) {
    return GEMFS_ERR_ISDIR;
  }
  if (user) {
    /* checked on the parsed name and the inode the write would replace */
    if (name_is_program(name)) {
      return GEMFS_ERR_DENIED;
    }
    if (existing != 0) {
      result = inode_read(existing, &old);
      if (result != GEMFS_OK) {
        return result;
      }
      if (old.flags & GEMFS_FLAG_SYSTEM) {
        return GEMFS_ERR_DENIED;
      }
    }
  }
  count = (size + GEMFS_BLOCK_SIZE - 1U) / GEMFS_BLOCK_SIZE;
  /* data, the pointer tables, and maybe a block for the directory entry */
  if ((uint64_t)count + (count > DIRECT) + 1U + double_tables(count) +
          (existing == 0) >
          free_blocks ||
      (existing == 0 && free_inodes == 0)) {
    return GEMFS_ERR_NOSPC;
  }

  /* 1. the new contents in new blocks; nothing points to them yet */
  memset(&empty, 0, sizeof(empty));
  memset(&fresh, 0, sizeof(fresh));
  fresh.type = GEMFS_TYPE_FILE;
  fresh.flags = (uint16_t)flags;
  fresh.size = size;
  fresh.parent = parent;
  fresh.version = version;
  result = build_begin(&build, &empty, &fresh, count);
  if (result != GEMFS_OK) {
    return result;
  }
  if (count > 0U) {
    result = build_write(&build, 0, size, source, ctx);
  }
  /* 2. the bitmap marks them used before anything points to them */
  if (result == GEMFS_OK) {
    result = bitmap_sync();
  }
  if (result == GEMFS_OK) {
    result = need_v4(&fresh);
  }
  if (result != GEMFS_OK) {
    build_undo(&build);
    build_end(&build);
    return result;
  }

  /* 3. the inode: for a new file before its directory entry */
  if (existing == 0) {
    number = inode_alloc();
    result = inode_write(number, &fresh);
    if (result == GEMFS_OK) {
      result = dir_add(parent, name, number, GEMFS_TYPE_FILE);
    }
    if (result != GEMFS_OK) {
      (void)inode_write(number, &empty);
      inode_release(number);
      build_undo(&build);
      build_end(&build);
      return result;
    }
  } else {
    result = inode_read(existing, &old);
    if (result == GEMFS_OK) {
      result = inode_write(existing, &fresh); /* the commit */
    }
    if (result != GEMFS_OK) {
      build_undo(&build);
      build_end(&build);
      return result;
    }
    /* 4. the old contents */
    map_forget(&map);
    inode_release_blocks(&old);
    result = bitmap_sync();
  }
  build_end(&build);
  generation++;
  return result == GEMFS_OK ? (int)size : result;
}

/*
 * Part of a file: len bytes at offset of an existing file, offset at most
 * its size (writing at the size appends). Only the blocks the range
 * touches are new; the rest of the file stays where it is.
 */
static int write_part(const char *path, uint32_t offset, uint32_t len,
                      gemfs_source_t source, void *ctx, int user) {
  gemfs_inode_t old;
  gemfs_inode_t fresh;
  build_t build;
  uint32_t number;
  uint32_t first;
  uint32_t last;
  uint32_t end;
  int result;

  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  map_forget(&map);
  result = path_walk(path, 0, &number, NULL);
  if (result == GEMFS_OK) {
    result = inode_read(number, &old);
  }
  if (result != GEMFS_OK) {
    return result;
  }
  if (old.type != GEMFS_TYPE_FILE) {
    return old.type == GEMFS_TYPE_DIR ? GEMFS_ERR_ISDIR : GEMFS_ERR_CORRUPT;
  }
  if (old.size > GEMFS_MAX_FILE_SIZE || offset > old.size) {
    return old.size > GEMFS_MAX_FILE_SIZE ? GEMFS_ERR_CORRUPT : GEMFS_ERR_TOOBIG;
  }
  if (user) {
    const char *name = strrchr(path, '/');

    if (name_is_program(name != NULL ? name + 1 : path) ||
        (old.flags & GEMFS_FLAG_SYSTEM)) {
      return GEMFS_ERR_DENIED;
    }
  }
  if (len == 0U) {
    return 0;
  }
  if (len > GEMFS_MAX_FILE_SIZE - offset) {
    return GEMFS_ERR_TOOBIG;
  }
  end = offset + len;
  first = offset / GEMFS_BLOCK_SIZE;
  last = (end - 1U) / GEMFS_BLOCK_SIZE;
  fresh = old;
  if (end > fresh.size) {
    fresh.size = end;
  }
  if ((uint64_t)(last - first + 1U) + 3U +
          double_tables(inode_block_count(&fresh)) >
      free_blocks) {
    return GEMFS_ERR_NOSPC;
  }
  result = build_begin(&build, &old, &fresh, last - first + 1U);
  if (result == GEMFS_OK) {
    result = build_write(&build, offset, len, source, ctx);
    if (result == GEMFS_OK) {
      result = bitmap_sync();
    }
    if (result == GEMFS_OK) {
      result = need_v4(&fresh);
    }
    if (result == GEMFS_OK) {
      result = inode_write(number, &fresh); /* the commit */
    }
    if (result != GEMFS_OK) {
      build_undo(&build);
    } else {
      map_forget(&map);
      build_release_replaced(&build, first, last);
      result = bitmap_sync();
      generation++;
    }
    build_end(&build);
  }
  return result == GEMFS_OK ? (int)len : result;
}

static int write_locked(const char *path, uint32_t size,
                        gemfs_source_t source, void *ctx, uint32_t flags,
                        uint32_t version, int user) {
  int result = fs_lock();

  if (result == GEMFS_OK) {
    result = gemfs_write_file(path, size, source, ctx, flags, version, user);
    fs_unlock();
  }
  return result;
}

int gemfs_write_from(const char *path, uint32_t size, gemfs_source_t source,
                     void *ctx, uint32_t flags, uint32_t version) {
  return write_locked(path, size, source, ctx, flags, version, 0);
}

int gemfs_write_user(const char *path, uint32_t size, gemfs_source_t source,
                     void *ctx) {
  return write_locked(path, size, source, ctx, 0, 0, 1);
}

static int write_part_locked(const char *path, uint32_t offset, uint32_t len,
                             gemfs_source_t source, void *ctx, int user) {
  int result = fs_lock();

  if (result == GEMFS_OK) {
    result = write_part(path, offset, len, source, ctx, user);
    fs_unlock();
  }
  return result;
}

int gemfs_write_part(const char *path, uint32_t offset, uint32_t len,
                     gemfs_source_t source, void *ctx) {
  return write_part_locked(path, offset, len, source, ctx, 0);
}

int gemfs_write_part_user(const char *path, uint32_t offset, uint32_t len,
                          gemfs_source_t source, void *ctx) {
  return write_part_locked(path, offset, len, source, ctx, 1);
}

static int mkdir_path(const char *path) {
  char name[GEMFS_NAME_MAX + 1];
  gemfs_inode_t dir;
  uint32_t parent;
  uint32_t existing;
  uint32_t number;
  int result;

  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  map_forget(&map);
  result = path_walk(path, 1, &parent, name);
  if (result == GEMFS_OK) {
    result = inode_read(parent, &dir);
  }
  if (result == GEMFS_OK) {
    result = dir_find(&dir, name, &existing, NULL, NULL);
  }
  if (result != GEMFS_OK) {
    return result;
  }
  if (existing != 0) {
    return GEMFS_ERR_EXIST;
  }
  if (!gemos_utf8_valid(name, strlen(name))) return GEMFS_ERR_NAME;
  if (free_inodes == 0) {
    return GEMFS_ERR_NOSPC;
  }
  number = inode_alloc();
  memset(&dir, 0, sizeof(dir));
  dir.type = GEMFS_TYPE_DIR;
  dir.parent = parent;
  result = inode_write(number, &dir);
  if (result == GEMFS_OK) {
    result = dir_add(parent, name, number, GEMFS_TYPE_DIR);
  }
  if (result != GEMFS_OK) {
    memset(&dir, 0, sizeof(dir));
    (void)inode_write(number, &dir);
    inode_release(number);
    return result;
  }
  generation++;
  return GEMFS_OK;
}

int gemfs_mkdir(const char *path) {
  int result = fs_lock();

  if (result == GEMFS_OK) {
    result = mkdir_path(path);
    fs_unlock();
  }
  return result;
}

/* A longer directory name must still leave every descendant addressable. */
static int rename_check_tree(uint32_t number, size_t length) {
  struct {
    uint32_t inode;
    uint32_t next;
    size_t length;
  } stack[MAX_DEPTH] = {{number, 0, length}};
  uint32_t depth = 1;
  uint32_t directory = 0;
  uint32_t loaded_block = 0;
  gemfs_inode_t dir;

  while (depth != 0) {
    uint32_t level = depth - 1;
    if (directory != stack[level].inode) {
      directory = stack[level].inode;
      int result = inode_read(directory, &dir);
      if (result != GEMFS_OK) {
        return result;
      }
      if (dir.type != GEMFS_TYPE_DIR || dir.size > DIRECT * GEMFS_BLOCK_SIZE) {
        return GEMFS_ERR_CORRUPT;
      }
    }

    uint32_t index = stack[level].next++;
    if (index >= inode_block_count(&dir) * ENTRIES_PER_BLOCK) {
      depth--;
      continue;
    }
    uint32_t block;
    int result = inode_map(&dir, index / ENTRIES_PER_BLOCK, &block);
    if (result != GEMFS_OK) {
      return result;
    }
    if (block != loaded_block) {
      result = block_read(block, dir_buf);
      if (result != GEMFS_OK) {
        return result;
      }
      loaded_block = block;
      fs_pause();
    }
    const gemfs_dirent_t *entry =
        (const gemfs_dirent_t *)(dir_buf + index % ENTRIES_PER_BLOCK * ENTRY_SIZE);
    if (!entry->inode) {
      continue;
    }
    size_t name_length = 0;
    while (name_length < sizeof(entry->name) && entry->name[name_length]) {
      name_length++;
    }
    if (name_length == sizeof(entry->name) || !gemfs_name_valid(entry->name)) {
      return GEMFS_ERR_CORRUPT;
    }
    length = stack[level].length + 1U + name_length;
    if (length >= GEMFS_PATH_MAX) {
      return GEMFS_ERR_NAME;
    }
    if (entry->type == GEMFS_TYPE_DIR) {
      if (depth == MAX_DEPTH) {
        return GEMFS_ERR_CORRUPT;
      }
      stack[depth].inode = entry->inode;
      stack[depth].next = 0;
      stack[depth++].length = length;
    }
  }
  return GEMFS_OK;
}

static int rename_path(const char *path, const char *new_name) {
  char name[GEMFS_NAME_MAX + 1];
  gemfs_inode_t dir;
  gemfs_inode_t inode;
  dirent_location_t where;
  uint32_t parent;
  uint32_t number;
  uint32_t existing;

  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  if (!gemfs_name_valid(new_name) || !gemos_utf8_valid(new_name, strlen(new_name))) {
    return GEMFS_ERR_NAME;
  }
  map_forget(&map);
  int result = path_walk(path, 1, &parent, name);
  if (result == GEMFS_OK) {
    result = inode_read(parent, &dir);
  }
  if (result == GEMFS_OK) {
    result = dir_find(&dir, name, &number, NULL, &where);
  }
  if (result != GEMFS_OK) {
    return result;
  }
  if (!number) {
    return GEMFS_ERR_NOENT;
  }
  if (strcmp(name, new_name) == 0) {
    return GEMFS_OK;
  }
  size_t old_length = strlen(path);
  if (path[old_length - 1] == '/') {
    old_length--;
  }
  size_t new_length = old_length - strlen(name) + strlen(new_name);
  if (new_length >= GEMFS_PATH_MAX) {
    return GEMFS_ERR_NAME;
  }
  result = dir_find(&dir, new_name, &existing, NULL, NULL);
  if (result != GEMFS_OK) {
    return result;
  }
  if (existing) {
    return GEMFS_ERR_EXIST;
  }
  result = inode_read(number, &inode);
  if (result != GEMFS_OK) {
    return result;
  }
  if (inode.parent != parent ||
      (inode.type != GEMFS_TYPE_FILE && inode.type != GEMFS_TYPE_DIR)) {
    return GEMFS_ERR_CORRUPT;
  }
  if (inode.flags & GEMFS_FLAG_SYSTEM) {
    return GEMFS_ERR_DENIED;
  }
  if (inode.type == GEMFS_TYPE_DIR && new_length > old_length) {
    result = rename_check_tree(number, new_length);
    if (result != GEMFS_OK) {
      return result;
    }
  }

  /* Only the sector with this entry changes. The inode and its blocks stay. */
  result = dev_read(where.lba, 1, sector_buf);
  if (result == GEMFS_OK) {
    gemfs_dirent_t *entry = (gemfs_dirent_t *)(sector_buf + where.offset);
    strncpy(entry->name, new_name, sizeof(entry->name));
    result = dev_write(where.lba, 1, sector_buf);
    if (result == GEMFS_OK) {
      generation++;
    }
  }
  return result;
}

int gemfs_rename(const char *path, const char *new_name) {
  int result = fs_lock();

  if (result == GEMFS_OK) {
    result = rename_path(path, new_name);
    fs_unlock();
  }
  return result;
}

/* Unlink one inode that is a file or an empty directory, then free it. */
static int gemfs_remove_one(uint32_t number) {
  gemfs_inode_t inode;
  gemfs_inode_t empty;
  int result = inode_read(number, &inode);

  if (result == GEMFS_OK) {
    result = dir_remove(inode.parent, number);
  }
  if (result != GEMFS_OK) {
    return result;
  }
  map_forget(&map);
  inode_release_blocks(&inode);
  result = bitmap_sync();
  memset(&empty, 0, sizeof(empty));
  if (result == GEMFS_OK) {
    result = inode_write(number, &empty);
  }
  if (result == GEMFS_OK) {
    inode_release(number);
  }
  return result;
}

static int delete_path(const char *path) {
  uint32_t stack[MAX_DEPTH];
  uint32_t depth = 0;
  uint32_t target;
  uint32_t current;
  int result;

  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  map_forget(&map);
  result = path_walk(path, 0, &target, NULL);
  if (result != GEMFS_OK) {
    return result;
  }
  if (target == ROOT) {
    return GEMFS_ERR_NAME;
  }

  /* depth first: a directory goes after everything in it */
  current = target;
  for (;;) {
    gemfs_inode_t inode;
    uint32_t child = 0;

    result = inode_read(current, &inode);
    if (result == GEMFS_OK && inode.type == GEMFS_TYPE_DIR) {
      result = dir_first(current, &child);
    }
    if (result != GEMFS_OK) {
      break;
    }
    if (child != 0) {
      if (depth == MAX_DEPTH) {
        result = GEMFS_ERR_CORRUPT;
        break;
      }
      stack[depth++] = current;
      current = child;
      continue;
    }
    result = gemfs_remove_one(current);
    if (result != GEMFS_OK || current == target) {
      break;
    }
    current = stack[--depth];
  }
  generation++;
  return result;
}

int gemfs_delete(const char *path) {
  int result = fs_lock();

  if (result == GEMFS_OK) {
    result = delete_path(path);
    fs_unlock();
  }
  return result;
}

/* -- delete and copy for processes ------------------------------------------- */

/* Entry `index` of a directory, read again for every step: the operations
 * done between two steps use dir_buf. Returns 1 past the last slot. */
static int dir_entry_at(uint32_t dir_number, uint32_t index,
                        gemfs_dirent_t *entry) {
  gemfs_inode_t dir;
  uint32_t block;
  int result = inode_read(dir_number, &dir);

  if (result != GEMFS_OK) {
    return result;
  }
  if (dir.type != GEMFS_TYPE_DIR || dir.size > DIRECT * GEMFS_BLOCK_SIZE) {
    return GEMFS_ERR_CORRUPT;
  }
  if (index >= inode_block_count(&dir) * ENTRIES_PER_BLOCK) {
    return 1;
  }
  result = inode_map(&dir, index / ENTRIES_PER_BLOCK, &block);
  if (result == GEMFS_OK) {
    result = block_read(block, dir_buf);
  }
  if (result != GEMFS_OK) {
    return result;
  }
  memcpy(entry, dir_buf + index % ENTRIES_PER_BLOCK * ENTRY_SIZE,
         sizeof(*entry));
  if (entry->inode != 0) {
    size_t length = 0;
    while (length < sizeof(entry->name) && entry->name[length]) {
      length++;
    }
    if (length == sizeof(entry->name) || !gemfs_name_valid(entry->name)) {
      return GEMFS_ERR_CORRUPT;
    }
  }
  return GEMFS_OK;
}

/* Processes neither change nor make programs: a delete or a copy for a
 * process refuses a tree with a system file or a *.ELF anywhere in it. */
static int user_tree_check(uint32_t number, const char *name) {
  struct {
    uint32_t inode;
    uint32_t next;
  } stack[MAX_DEPTH];
  uint32_t depth = 0;
  gemfs_inode_t inode;
  int result = inode_read(number, &inode);

  if (result != GEMFS_OK) {
    return result;
  }
  if ((inode.flags & GEMFS_FLAG_SYSTEM) || name_is_program(name)) {
    return GEMFS_ERR_DENIED;
  }
  if (inode.type == GEMFS_TYPE_DIR) {
    stack[depth].inode = number;
    stack[depth++].next = 0;
  }
  while (depth != 0) {
    gemfs_dirent_t entry;
    uint32_t level = depth - 1;

    result = dir_entry_at(stack[level].inode, stack[level].next++, &entry);
    if (result == 1) {
      depth--;
      continue;
    }
    if (result != GEMFS_OK) {
      return result;
    }
    if (entry.inode == 0) {
      continue;
    }
    fs_pause();
    result = inode_read(entry.inode, &inode);
    if (result != GEMFS_OK) {
      return result;
    }
    if ((inode.flags & GEMFS_FLAG_SYSTEM) || name_is_program(entry.name)) {
      return GEMFS_ERR_DENIED;
    }
    if (inode.type == GEMFS_TYPE_DIR) {
      if (depth == MAX_DEPTH) {
        return GEMFS_ERR_CORRUPT;
      }
      stack[depth].inode = entry.inode;
      stack[depth++].next = 0;
    }
  }
  return GEMFS_OK;
}

static int delete_user_path(const char *path) {
  char name[GEMFS_NAME_MAX + 1];
  uint32_t parent;
  uint32_t number;
  int result;

  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  map_forget(&map);
  result = path_walk(path, 1, &parent, name);
  if (result == GEMFS_OK) {
    result = path_walk(path, 0, &number, NULL);
  }
  if (result == GEMFS_OK) {
    result = user_tree_check(number, name);
  }
  return result == GEMFS_OK ? delete_path(path) : result;
}

int gemfs_delete_user(const char *path) {
  int result = fs_lock();

  if (result == GEMFS_OK) {
    result = delete_user_path(path);
    fs_unlock();
  }
  return result;
}

/* The file being copied: its inode and its pointer tables, apart from map
 * and data_buf, which the write of the copy uses. */
static gemfs_inode_t copy_inode;
static map_cache_t copy_map;

static int copy_source(void *ctx, uint32_t offset, void *dst, uint32_t len) {
  uint32_t block;

  (void)ctx;
  if (scheduler_kill_pending() || copy_job_cancelled() ||
      inode_map_with(&copy_map, &copy_inode, offset / GEMFS_BLOCK_SIZE,
                     &block) != GEMFS_OK ||
      block_read(block, dst) != GEMFS_OK) {
    return -1;
  }
  memset((uint8_t *)dst + len, 0, GEMFS_BLOCK_SIZE - len);
  return 0;
}

static int copy_file(uint32_t number, const char *dst) {
  int result = inode_read(number, &copy_inode);

  if (result != GEMFS_OK) {
    return result;
  }
  if (copy_inode.type != GEMFS_TYPE_FILE ||
      copy_inode.size > GEMFS_MAX_FILE_SIZE) {
    return GEMFS_ERR_CORRUPT;
  }
  map_forget(&copy_map);
  result = gemfs_write_file(dst, copy_inode.size, copy_source, NULL, 0, 0, 1);
  return result < 0 ? result : GEMFS_OK;
}

/* Every directory under src, and every file, again under dst. */
static int copy_tree(uint32_t number, const char *dst) {
  struct {
    uint32_t inode;
    uint32_t next;
    uint32_t length;
  } stack[MAX_DEPTH];
  char path[GEMFS_PATH_MAX];
  uint32_t depth = 1;
  int result = mkdir_path(dst);

  if (result != GEMFS_OK) {
    return result;
  }
  strcpy(path, dst);
  stack[0].inode = number;
  stack[0].next = 0;
  stack[0].length = (uint32_t)strlen(path);
  while (depth != 0) {
    gemfs_dirent_t entry;
    gemfs_inode_t inode;
    uint32_t level = depth - 1;
    uint32_t length = stack[level].length;
    size_t name_length;

    if (copy_job_cancelled()) return GEMFS_ERR_STOPPED;
    result = dir_entry_at(stack[level].inode, stack[level].next++, &entry);
    if (result == 1) {
      depth--;
      continue;
    }
    if (result != GEMFS_OK) {
      return result;
    }
    if (entry.inode == 0) {
      continue;
    }
    name_length = strlen(entry.name);
    if (length + 1U + name_length >= GEMFS_PATH_MAX) {
      return GEMFS_ERR_NAME;
    }
    path[length] = '/';
    memcpy(path + length + 1, entry.name, name_length + 1U);
    result = inode_read(entry.inode, &inode);
    if (result != GEMFS_OK) {
      return result;
    }
    if (inode.type == GEMFS_TYPE_DIR) {
      if (depth == MAX_DEPTH) {
        return GEMFS_ERR_CORRUPT;
      }
      result = mkdir_path(path);
      stack[depth].inode = entry.inode;
      stack[depth].next = 0;
      stack[depth++].length = length + 1U + (uint32_t)name_length;
    } else {
      result = copy_file(entry.inode, path);
    }
    if (result != GEMFS_OK) {
      return result;
    }
  }
  return GEMFS_OK;
}

static int copy_user_path(const char *src, const char *dst) {
  char name[GEMFS_NAME_MAX + 1];
  gemfs_inode_t inode;
  uint32_t parent;
  uint32_t number;
  uint32_t existing;
  int result;

  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  map_forget(&map);
  result = path_walk(src, 1, &parent, name);
  if (result == GEMFS_OK) {
    result = path_walk(src, 0, &number, NULL);
  }
  if (result == GEMFS_OK) {
    result = user_tree_check(number, name);
  }
  if (result != GEMFS_OK) {
    return result;
  }
  result = path_walk(dst, 0, &existing, NULL);
  if (result == GEMFS_OK) {
    return GEMFS_ERR_EXIST;
  }
  if (result != GEMFS_ERR_NOENT) {
    return result;
  }
  result = path_walk(dst, 1, &parent, name);
  if (result != GEMFS_OK) {
    return result;
  }
  if (name_is_program(name)) {
    return GEMFS_ERR_DENIED;
  }
  /* a directory is never copied into itself */
  for (uint32_t up = parent; up != ROOT; up = inode.parent) {
    if (up == number) {
      return GEMFS_ERR_NAME;
    }
    result = inode_read(up, &inode);
    if (result != GEMFS_OK) {
      return result;
    }
  }
  if (number == ROOT) {
    return GEMFS_ERR_NAME;
  }
  result = inode_read(number, &inode);
  if (result != GEMFS_OK) {
    return result;
  }
  if (copy_job_cancelled()) return GEMFS_ERR_STOPPED;
  result = inode.type == GEMFS_TYPE_DIR ? copy_tree(number, dst)
                                        : copy_file(number, dst);
  if (result == GEMFS_OK && copy_job_cancelled()) result = GEMFS_ERR_STOPPED;
  if (result != GEMFS_OK) {
    /* a copy is all or nothing: what was made goes */
    map_forget(&map);
    if (path_walk(dst, 0, &existing, NULL) == GEMFS_OK) {
      (void)delete_path(dst);
    }
  }
  return result;
}

int gemfs_copy_user(const char *src, const char *dst) {
  int result = fs_lock();

  if (result == GEMFS_OK) {
    result = copy_user_path(src, dst);
    fs_unlock();
  }
  return result;
}

static int import_tree_locked(const char *path, gemfs_import_next_t next,
                              gemfs_source_t source, void *ctx) {
  uint32_t existing;
  int result = path_walk(path, 0, &existing, NULL);
  if (result != GEMFS_ERR_NOENT)
    return result == GEMFS_OK ? GEMFS_ERR_EXIST : result;

  char full[GEMFS_PATH_MAX];
  size_t length = strlen(path);
  strcpy(full, path);
  int wrote_root = 0;
  for (;;) {
    gemfs_import_entry_t item;
    if (copy_job_cancelled()) { result = GEMFS_ERR_STOPPED; break; }
    result = next(ctx, &item);
    if (copy_job_cancelled()) { result = GEMFS_ERR_STOPPED; break; }
    if (result == 1) return wrote_root ? GEMFS_OK : GEMFS_ERR_SOURCE;
    if (result != GEMFS_OK) break;
    if (scheduler_kill_pending()) { result = GEMFS_ERR_STOPPED; break; }

    size_t tail = strlen(item.relative);
    if ((!wrote_root && tail) || (wrote_root && !tail) ||
        (tail && length + 1U + tail >= sizeof(full))) {
      result = GEMFS_ERR_NAME;
      break;
    }
    if (tail) {
      full[length] = '/';
      memcpy(full + length + 1, item.relative, tail + 1U);
    }
    const char *leaf = strrchr(full, '/');
    if (name_is_program(leaf ? leaf + 1 : full)) {
      result = GEMFS_ERR_DENIED;
      break;
    }

    result = path_walk(full, 0, &existing, NULL);
    if (result != GEMFS_ERR_NOENT) {
      if (result == GEMFS_OK) result = GEMFS_ERR_NAME;
      break;
    }
    result = item.directory ? mkdir_path(full) :
                              gemfs_write_file(full, item.size, source, ctx, 0, 0, 1);
    if (result < 0) {
      if (!wrote_root && path_walk(path, 0, &existing, NULL) == GEMFS_OK)
        wrote_root = 1;
      break;
    }
    wrote_root = 1;
  }
  if (wrote_root) (void)delete_path(path);
  return result;
}

int gemfs_import_tree(const char *path, gemfs_import_next_t next,
                      gemfs_source_t source, void *ctx) {
  int result = fs_lock();
  if (result != GEMFS_OK) return result;
  result = fs_device < 0 ? GEMFS_ERR_NOFS : import_tree_locked(path, next, source, ctx);
  fs_unlock();
  return result;
}

static int list_path(const char *path, gemfs_list_fn_t fn, void *ctx,
                     uint32_t first, gemos_directory_info_t *details) {
  gemfs_inode_t dir;
  uint32_t number;
  uint32_t blocks;
  int count = 0;
  int result;

  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  map_forget(&map);
  result = path_walk(path, 0, &number, NULL);
  if (result == GEMFS_OK) {
    result = inode_read(number, &dir);
  }
  if (result != GEMFS_OK) {
    return result;
  }
  if (dir.type != GEMFS_TYPE_DIR) {
    return GEMFS_ERR_NOTDIR;
  }
  blocks = inode_block_count(&dir);
  for (uint32_t i = 0; i < blocks; ++i) {
    uint32_t block;

    result = inode_map(&dir, i, &block);
    if (result == GEMFS_OK) {
      result = block_read(block, dir_buf);
    }
    if (result != GEMFS_OK) {
      return result;
    }
    uint32_t info_lba = UINT32_MAX;
    for (uint32_t slot = 0; slot < ENTRIES_PER_BLOCK; ++slot) {
      const gemfs_dirent_t *entry =
          (const gemfs_dirent_t *)(dir_buf + slot * ENTRY_SIZE);
      gemfs_entry_t info;

      if (entry->inode == 0) {
        continue;
      }
      info.inode = entry->inode;
      info.type = entry->type;
      memcpy(info.name, entry->name, GEMFS_NAME_MAX);
      info.name[GEMFS_NAME_MAX] = '\0';
      if (details && (uint32_t)count >= first &&
          (uint32_t)count - first < GEMOS_DIRECTORY_PAGE) {
        gemfs_inode_t child;
        gemos_directory_info_t *out = &details[(uint32_t)count - first];
        out->flags = GEMOS_ENTRY_INFO_UNKNOWN;
        if (inode_ok(entry->inode)) {
          uint32_t lba = inode_lba(entry->inode);
          if (info_lba != lba) {
            info_lba = dev_read(lba, 1, sector_buf) == GEMFS_OK ? lba : UINT32_MAX;
            fs_pause();
          }
          if (info_lba == lba) {
            memcpy(&child, sector_buf + (entry->inode % INODES_PER_SECTOR) * INODE_SIZE, INODE_SIZE);
            out->size = child.type == GEMFS_TYPE_FILE ? child.size : 0;
            out->flags = (child.flags & GEMFS_FLAG_SYSTEM) ? GEMOS_FILE_SYSTEM : 0;
          }
        }
      }
      if (fn != NULL) fn(ctx, &info);
      count++;
    }
    fs_pause();
  }
  return count;
}

int gemfs_list_sized(const char *path, gemfs_list_fn_t fn, void *ctx,
                     uint32_t *listed_generation, uint32_t first,
                     gemos_directory_info_t *details) {
  int result = fs_lock();

  if (result == GEMFS_OK) {
    result = list_path(path, fn, ctx, first, details);
    if (listed_generation != NULL) {
      *listed_generation = generation;
    }
    fs_unlock();
  }
  return result;
}

int gemfs_list(const char *path, gemfs_list_fn_t fn, void *ctx,
               uint32_t *listed_generation) {
  return gemfs_list_sized(path, fn, ctx, listed_generation, 0, NULL);
}

int gemfs_usage(gemfs_usage_t *usage) {
  int result;

  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  result = fs_lock(); /* not half way through a write */
  if (result == GEMFS_OK) {
    usage->total_blocks = sb.total_blocks;
    usage->free_blocks = free_blocks;
    usage->total_inodes = sb.inode_count - 1U;
    usage->free_inodes = free_inodes;
    fs_unlock();
  }
  return result;
}

const char *gemfs_error(int error) {
  switch (error) {
  case GEMFS_OK: return "ok";
  case GEMFS_ERR_NOFS: return "no file system";
  case GEMFS_ERR_NOENT: return "no such file or directory";
  case GEMFS_ERR_EXIST: return "already exists";
  case GEMFS_ERR_NOTDIR: return "not a directory";
  case GEMFS_ERR_ISDIR: return "is a directory";
  case GEMFS_ERR_NOSPC: return "disk full";
  case GEMFS_ERR_TOOBIG: return "file too big";
  case GEMFS_ERR_NAME: return "bad name";
  case GEMFS_ERR_IO: return "disk error";
  case GEMFS_ERR_CORRUPT: return "corrupted file system";
  case GEMFS_ERR_SOURCE: return "the data could not be copied";
  case GEMFS_ERR_DENIED: return "protected file";
  case GEMFS_ERR_STOPPED: return "the process was killed";
  case GEMFS_ERR_NOBOOT: return "not a system disk";
  default: return "unknown error";
  }
}
