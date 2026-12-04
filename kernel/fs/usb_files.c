#include <gemos/utf8.h>
#include "usb_files.h"
#include "copy_job.h"
#include "fat.h"
#include "gemfs.h"
#include "../../drivers/usb.h"
#include "../include/heap.h"
#include "../scheduler.h"
#include <gemos/syscall_abi.h>
#include <string.h>

#define IMPORT_DEPTH 32U

static int medium_error(int error) {
  switch (error) {
  case USB_ERR_NO_CONTROLLER: case USB_ERR_NO_DEVICE: case USB_ERR_UNSUPPORTED:
    return GEMOS_ERR_NO_DISK;
  case USB_ERR_BUSY: return GEMOS_ERR_BUSY;
  case FAT_ERR_FORMAT: case FAT_ERR_CORRUPT: return GEMOS_ERR_FORMAT;
  case FAT_ERR_NOENT: return GEMOS_ERR_NOENT;
  case FAT_ERR_NOMEM: return GEMOS_ERR_NOMEM;
  default: return GEMOS_ERR_IO;
  }
}

static void close_stick(void) {
  fat_unmount();
  usb_disk_end();
}

static int open_stick(uint32_t identity) {
  int error = usb_disk_begin();
  if (error != USB_OK) return medium_error(error);
  error = fat_mount(usb_disk_read, usb_disk_sectors());
  if (error != FAT_OK) {
    close_stick();
    return medium_error(error);
  }
  if (identity && identity != fat_identity()) {
    close_stick();
    return GEMOS_ERR_NOENT;
  }
  return GEMOS_OK;
}

static uint32_t token(const fat_entry_t *entry) {
  uint32_t hash = (entry->slot + 1U) * 16777619U ^ entry->file.cluster;
  hash = (hash ^ entry->file.size) * 16777619U ^ (uint32_t)entry->directory;
  for (const char *p = entry->name; *p; ++p)
    hash = (hash ^ (uint8_t)*p) * 16777619U;
  return hash ? hash : 1;
}

/* Keep full FAT identities in the entry token. Fit the on-screen name and
 * the GemFS target in 55 bytes, keeping the extension when shortening. */
static void entry_name(const fat_entry_t *entry, char dest[GEMOS_NAME_BYTES]) {
  size_t length = strlen(entry->name);
  if (length < GEMOS_NAME_BYTES) {
    memcpy(dest, entry->name, length + 1U);
    return;
  }
  const char *ext = entry->directory ? NULL : strrchr(entry->name, '.');
  size_t suffix = ext ? strlen(ext) : 0;
  if (suffix > 8) suffix = 0;
  size_t room = GEMOS_NAME_BYTES - 1U - suffix - 9U;
  size_t stem = gemos_utf8_prefix(entry->name, length, room);
  memcpy(dest, entry->name, stem);
  dest[stem++] = '~';
  static const char hex[] = "0123456789abcdef";
  uint32_t key = token(entry);
  for (int shift = 28; shift >= 0; shift -= 4) dest[stem++] = hex[(key >> shift) & 15U];
  if (suffix) memcpy(dest + stem, ext, suffix);
  dest[stem + suffix] = 0;
}

static int find(uint32_t directory, uint32_t key, fat_entry_t *found) {
  fat_directory_t iter;
  fat_entry_t entry;
  int status = fat_dir_open(directory, &iter);
  if (status != FAT_OK) return status;
  int one = 0;
  while ((status = fat_dir_next(&iter, &entry)) == FAT_OK) {
    if (token(&entry) != key) continue;
    if (one) return FAT_ERR_CORRUPT;
    *found = entry;
    one = 1;
  }
  return status != FAT_END ? status : one ? FAT_OK : FAT_ERR_NOENT;
}

int usb_files_directory(const gemos_usb_ref_t *ref, uint32_t first,
                        gemos_directory_page_t *page, uint32_t *directory,
                        gemos_directory_info_t *details) {
  if (!ref->media && (ref->directory || ref->entry)) return GEMOS_ERR_INVAL;
  int result = open_stick(ref->media);
  if (result != GEMOS_OK) return result;
  uint32_t opened = ref->directory;
  fat_entry_t item;
  if (ref->entry) {
    result = find(opened, ref->entry, &item);
    if (result == FAT_OK) {
      if (!item.directory || !item.file.cluster) result = FAT_ERR_NOENT;
      else opened = item.file.cluster;
    }
  }
  fat_directory_t iter;
  if (result == FAT_OK) result = fat_dir_open(opened, &iter);
  if (result == FAT_OK) {
    page->generation = fat_identity();
    while ((result = fat_dir_next(&iter, &item)) == FAT_OK) {
      if (page->total++ < first || page->count == GEMOS_DIRECTORY_PAGE) continue;
      if (details) details[page->count].size = item.directory ? 0 : item.file.size;
      gemos_directory_entry_t *entry = &page->entries[page->count++];
      entry->inode = token(&item);
      entry->type = item.directory ? GEMOS_DIRECTORY : GEMOS_FILE;
      entry_name(&item, entry->name);
    }
  }
  *directory = opened;
  close_stick();
  return result == FAT_END ? GEMOS_OK : medium_error(result);
}

typedef struct {
  fat_directory_t iterator;
  uint32_t cluster, length;
} folder_t;

typedef struct {
  fat_entry_t root;
  fat_stream_t stream;
  folder_t folders[IMPORT_DEPTH];
  uint32_t depth;
  char relative[GEMFS_PATH_MAX];
  int started, medium_status;
} import_t;

static int import_next(void *context, gemfs_import_entry_t *out) {
  import_t *copy = context;
  fat_entry_t entry;
  if (!copy->started) {
    copy->started = 1;
    entry = copy->root;
    copy->relative[0] = 0;
  } else {
    while (copy->depth) {
      folder_t *parent = &copy->folders[copy->depth - 1U];
      int status = fat_dir_next(&parent->iterator, &entry);
      if (status == FAT_END) { --copy->depth; continue; }
      if (status != FAT_OK) {
        copy->medium_status = status;
        return GEMFS_ERR_SOURCE;
      }
      uint32_t length = parent->length;
      char name[GEMOS_NAME_BYTES];
      entry_name(&entry, name);
      if (!gemfs_name_valid(name)) return GEMFS_ERR_NAME;
      if (length) copy->relative[length++] = '/';
      size_t tail = strlen(name);
      if (length + tail >= sizeof(copy->relative)) return GEMFS_ERR_NAME;
      memcpy(copy->relative + length, name, tail + 1U);
      break;
    }
    if (!copy->depth) return 1;
  }
  strcpy(out->relative, copy->relative);
  out->size = entry.file.size;
  out->directory = entry.directory;
  if (entry.directory) {
    if (!entry.file.cluster || copy->depth == IMPORT_DEPTH) return GEMFS_ERR_CORRUPT;
    for (uint32_t i = 0; i < copy->depth; ++i)
      if (copy->folders[i].cluster == entry.file.cluster) return GEMFS_ERR_CORRUPT;
    folder_t *folder = &copy->folders[copy->depth++];
    folder->cluster = entry.file.cluster;
    folder->length = (uint32_t)strlen(copy->relative);
    int status = fat_dir_open(folder->cluster, &folder->iterator);
    if (status != FAT_OK) {
      copy->medium_status = status;
      return GEMFS_ERR_SOURCE;
    }
  } else {
    fat_stream_open(&entry.file, &copy->stream);
  }
  return GEMFS_OK;
}

static int import_bytes(void *context, uint32_t offset, void *dst, uint32_t length) {
  import_t *copy = context;
  if (scheduler_kill_pending() || copy_job_cancelled() || offset != copy->stream.pos) return -1;
  int read = fat_stream_read(&copy->stream, dst, length);
  if (read < 0) copy->medium_status = read;
  return read == (int)length ? 0 : -1;
}

int usb_files_copy(const gemos_usb_ref_t *ref, const char *target) {
  if (!ref->media || !ref->entry) return GEMOS_ERR_INVAL;
  int result = open_stick(ref->media);
  if (result != GEMOS_OK) return result;
  import_t *copy = kalloc(sizeof(*copy));
  if (!copy) { close_stick(); return GEMOS_ERR_NOMEM; }
  copy->depth = 0;
  copy->started = 0;
  copy->medium_status = FAT_OK;
  result = find(ref->directory, ref->entry, &copy->root);
  if (result == FAT_OK) {
    int imported = gemfs_import_tree(target, import_next, import_bytes, copy);
    switch (imported) {
    case GEMFS_OK: result = GEMOS_OK; break;
    case GEMFS_ERR_NOFS: result = GEMOS_ERR_NOFS; break;
    case GEMFS_ERR_EXIST: result = GEMOS_ERR_EXIST; break;
    case GEMFS_ERR_NOENT: result = GEMOS_ERR_NOENT; break;
    case GEMFS_ERR_DENIED: result = GEMOS_ERR_DENIED; break;
    case GEMFS_ERR_NOSPC: case GEMFS_ERR_TOOBIG: result = GEMOS_ERR_TOO_BIG; break;
    case GEMFS_ERR_NAME: result = GEMOS_ERR_INVAL; break;
    case GEMFS_ERR_CORRUPT: result = GEMOS_ERR_FORMAT; break;
    default: result = medium_error(copy->medium_status); break;
    }
  } else {
    result = medium_error(result);
  }
  kfree(copy);
  close_stick();
  return result;
}
