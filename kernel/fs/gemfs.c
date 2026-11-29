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
#define MAX_FILE_BLOCKS (DIRECT + POINTERS)
#define MAX_FS_BLOCKS (1U << 20)
#define MIN_INODES 64U
#define MAX_INODES 8192U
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
  uint8_t reserved[444];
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
  uint32_t reserved[15];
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

static uint8_t data_buf[GEMFS_BLOCK_SIZE];  /* file data */
static uint8_t dir_buf[GEMFS_BLOCK_SIZE];   /* directory blocks */
static uint32_t map_buf[POINTERS];          /* an indirect block */
static uint32_t map_block;                  /* block in map_buf, 0 = none */
static uint8_t sector_buf[SECTOR_SIZE];     /* superblock, inode sectors */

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
    if (scheduler_kill_pending()) {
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

static int data_block_ok(uint32_t block) {
  return block >= sb.data_start && block < sb.total_blocks;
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

/* Write the changed bitmap sectors. */
static int bitmap_sync(void) {
  int result = GEMFS_OK;

  if (dirty_lo == 0xFFFFFFFFU) {
    return GEMFS_OK;
  }
  for (uint32_t s = dirty_lo; s <= dirty_hi && result == GEMFS_OK; ++s) {
    result = dev_write(sb.bitmap_start * SECTORS_PER_BLOCK + s, 1,
                       bitmap + s * SECTOR_SIZE);
  }
  dirty_lo = 0xFFFFFFFFU;
  dirty_hi = 0;
  return result;
}

static uint32_t block_alloc(void) {
  uint32_t span = sb.total_blocks - sb.data_start;

  for (uint32_t i = 0; i < span; ++i) {
    uint32_t block = sb.data_start + (alloc_hint + i) % span;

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

/* Disk block of block `index` of an inode. */
static int inode_map(const gemfs_inode_t *inode, uint32_t index,
                     uint32_t *block) {
  uint32_t found;

  if (index >= inode_block_count(inode) || index >= MAX_FILE_BLOCKS) {
    return GEMFS_ERR_CORRUPT;
  }
  if (index < DIRECT) {
    found = inode->direct[index];
  } else {
    if (!data_block_ok(inode->indirect)) {
      return GEMFS_ERR_CORRUPT;
    }
    if (map_block != inode->indirect) {
      int result = block_read(inode->indirect, map_buf);

      if (result != GEMFS_OK) {
        map_block = 0;
        return result;
      }
      map_block = inode->indirect;
    }
    found = map_buf[index - DIRECT];
  }
  if (!data_block_ok(found)) {
    return GEMFS_ERR_CORRUPT;
  }
  *block = found;
  return GEMFS_OK;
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
  if (count > DIRECT) {
    block_release(inode->indirect);
  }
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

static const char *gemfs_check_super(const gemfs_super_t *s,
                                     uint32_t disk_sectors) {
  uint32_t bitmap_blocks;
  uint32_t inode_blocks;

  if (memcmp(s->magic, gemfs_magic, sizeof(gemfs_magic)) != 0) {
    return "no GemFS signature";
  }
  if (s->version != 3U || s->block_size != GEMFS_BLOCK_SIZE) {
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
  bitmap_blocks = (s->total_blocks + BITS_PER_BLOCK - 1U) / BITS_PER_BLOCK;
  inode_blocks = s->inode_count / INODES_PER_BLOCK;
  if (s->bitmap_start != 1U || s->bitmap_blocks != bitmap_blocks ||
      s->inode_start != 1U + bitmap_blocks || s->inode_blocks != inode_blocks ||
      s->data_start != s->inode_start + inode_blocks ||
      s->data_start >= s->total_blocks) {
    return "inconsistent layout";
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
static const char *gemfs_load(int device) {
  gemfs_inode_t root;
  uint32_t bitmap_bytes = sb.bitmap_blocks * GEMFS_BLOCK_SIZE;

  bitmap = (uint8_t *)kalloc(bitmap_bytes);
  inode_used = (uint8_t *)kalloc(sb.inode_count / 8U);
  if (bitmap == NULL || inode_used == NULL) {
    return "no memory for the bitmap";
  }
  fs_device = device; /* for dev_read; the disk is still read-only */
  for (uint32_t i = 0; i < sb.bitmap_blocks; ++i) {
    if (block_read(sb.bitmap_start + i, bitmap + i * GEMFS_BLOCK_SIZE) !=
        GEMFS_OK) {
      return "cannot read the bitmap";
    }
  }
  for (uint32_t block = 0; block < sb.data_start; ++block) {
    if (!block_in_use(block)) {
      return "bitmap marks metadata free";
    }
  }
  free_blocks = 0;
  for (uint32_t block = sb.data_start; block < sb.total_blocks; ++block) {
    if (!block_in_use(block)) {
      free_blocks++;
    }
  }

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
  return blocks > DIRECT ? walk_own(walk, inode.indirect) : NULL;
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

static void gemfs_reclaim(void) {
  uint32_t owned_bytes = sb.bitmap_blocks * GEMFS_BLOCK_SIZE;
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
    map_block = 0;
    ata_allow_writes(device); /* the only disk the kernel may change */
    serial_print("[GemFS] Mounted GemFS v3 on ");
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
    gemfs_reclaim();
  }

  if (fs_device < 0) {
    serial_print("[GemFS] No GemFS disk: running without a file system\n");
  }
}

int gemfs_available(void) { return fs_device >= 0; }

int gemfs_device(void) { return fs_device; }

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
  super->version = 3U;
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
  map_block = 0;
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
  map_block = 0;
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
  map_block = 0;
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

/* Give back the blocks of a write that did not complete. */
static void gemfs_undo_blocks(const gemfs_inode_t *inode, uint32_t allocated) {
  for (uint32_t i = 0; i < allocated; ++i) {
    block_release(i < DIRECT ? inode->direct[i] : map_buf[i - DIRECT]);
  }
  if (inode->indirect != 0) {
    block_release(inode->indirect);
  }
  map_block = 0;
  (void)bitmap_sync();
}

/* A program: a name ending in ".ELF", in any case. */
static int name_is_program(const char *name) {
  size_t length = strlen(name);

  return length >= 4 && name[length - 4] == '.' &&
         (name[length - 3] | 0x20) == 'e' && (name[length - 2] | 0x20) == 'l' &&
         (name[length - 1] | 0x20) == 'f';
}

static int gemfs_write_file(const char *path, uint32_t size,
                            gemfs_source_t source, void *ctx, uint32_t flags,
                            uint32_t version, int user) {
  char name[GEMFS_NAME_MAX + 1];
  gemfs_inode_t fresh;
  gemfs_inode_t old;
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
  map_block = 0;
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
  /* data, the indirect block, and maybe a block for the directory entry */
  if (count + (count > DIRECT) + (existing == 0) > free_blocks ||
      (existing == 0 && free_inodes == 0)) {
    return GEMFS_ERR_NOSPC;
  }

  /* 1. new blocks, marked used on the disk before anything points to them */
  memset(&fresh, 0, sizeof(fresh));
  fresh.type = GEMFS_TYPE_FILE;
  fresh.flags = (uint16_t)flags;
  fresh.size = size;
  fresh.parent = parent;
  fresh.version = version;
  map_block = 0; /* map_buf holds the new table, not a cached block */
  if (count > DIRECT) {
    memset(map_buf, 0, sizeof(map_buf));
    fresh.indirect = block_alloc();
    if (fresh.indirect == 0) {
      return GEMFS_ERR_NOSPC;
    }
  }
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t block = block_alloc();

    if (block == 0) { /* the free count was wrong */
      gemfs_undo_blocks(&fresh, i);
      return GEMFS_ERR_CORRUPT;
    }
    if (i < DIRECT) {
      fresh.direct[i] = block;
    } else {
      map_buf[i - DIRECT] = block;
    }
  }
  result = bitmap_sync();

  /* 2. the data */
  for (uint32_t i = 0; i < count && result == GEMFS_OK; ++i) {
    uint32_t offset = i * GEMFS_BLOCK_SIZE;
    uint32_t chunk = size - offset < GEMFS_BLOCK_SIZE ? size - offset
                                                       : GEMFS_BLOCK_SIZE;

    if (i > 0) {
      fs_pause();
    }
    memset(data_buf + chunk, 0, GEMFS_BLOCK_SIZE - chunk);
    if (source(ctx, offset, data_buf, chunk) != 0) {
      result = GEMFS_ERR_SOURCE;
      break;
    }
    result = block_write(i < DIRECT ? fresh.direct[i] : map_buf[i - DIRECT],
                         data_buf);
  }
  if (result == GEMFS_OK && count > DIRECT) {
    result = block_write(fresh.indirect, map_buf);
  }
  if (result != GEMFS_OK) {
    gemfs_undo_blocks(&fresh, count);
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
      memset(&old, 0, sizeof(old));
      (void)inode_write(number, &old);
      inode_release(number);
      gemfs_undo_blocks(&fresh, count);
      return result;
    }
  } else {
    result = inode_read(existing, &old);
    if (result == GEMFS_OK) {
      result = inode_write(existing, &fresh); /* the commit */
    }
    if (result != GEMFS_OK) {
      gemfs_undo_blocks(&fresh, count);
      return result;
    }
    /* 4. the old contents */
    map_block = 0;
    inode_release_blocks(&old);
    result = bitmap_sync();
  }
  generation++;
  return result == GEMFS_OK ? (int)size : result;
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
  map_block = 0;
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
  if (!gemfs_name_valid(new_name)) {
    return GEMFS_ERR_NAME;
  }
  map_block = 0;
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
  map_block = 0;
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
  map_block = 0;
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
  map_block = 0;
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

/* The file being copied: its inode and its indirect block, apart from
 * map_buf and data_buf, which the write of the copy uses. */
static gemfs_inode_t copy_inode;
static uint32_t copy_map[POINTERS];

static int copy_source(void *ctx, uint32_t offset, void *dst, uint32_t len) {
  uint32_t index = offset / GEMFS_BLOCK_SIZE;
  uint32_t block =
      index < DIRECT ? copy_inode.direct[index] : copy_map[index - DIRECT];

  (void)ctx;
  if (scheduler_kill_pending() || !data_block_ok(block) ||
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
  if (inode_block_count(&copy_inode) > DIRECT) {
    if (!data_block_ok(copy_inode.indirect)) {
      return GEMFS_ERR_CORRUPT;
    }
    result = block_read(copy_inode.indirect, copy_map);
    if (result != GEMFS_OK) {
      return result;
    }
  }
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
  map_block = 0;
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
  result = inode.type == GEMFS_TYPE_DIR ? copy_tree(number, dst)
                                        : copy_file(number, dst);
  if (result != GEMFS_OK) {
    /* a copy is all or nothing: what was made goes */
    map_block = 0;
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

static int list_path(const char *path, gemfs_list_fn_t fn, void *ctx) {
  gemfs_inode_t dir;
  uint32_t number;
  uint32_t blocks;
  int count = 0;
  int result;

  if (fs_device < 0) {
    return GEMFS_ERR_NOFS;
  }
  map_block = 0;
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
      if (fn != NULL) {
        fn(ctx, &info);
      }
      count++;
    }
    fs_pause();
  }
  return count;
}

int gemfs_list(const char *path, gemfs_list_fn_t fn, void *ctx,
               uint32_t *listed_generation) {
  int result = fs_lock();

  if (result == GEMFS_OK) {
    result = list_path(path, fn, ctx);
    if (listed_generation != NULL) {
      *listed_generation = generation;
    }
    fs_unlock();
  }
  return result;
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
