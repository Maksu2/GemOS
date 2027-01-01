/*
 * Packages: listing, checking and installing GPK files (kernel/pkg/gpk.h)
 * from a USB stick (FAT), an ISO 9660 CD or the FAT12 floppy in drive A.
 *
 * Installing an app writes everything to /Apps/<name>.new first, then
 * deletes the old /Apps/<name> and renames the new directory: until the
 * rename, the old version is complete. A system package replaces the
 * kernel in the boot area of the system disk (gemfs_write_boot_kernel);
 * the programs built into the new kernel reach GemFS at the next start,
 * as always (process_seed_userland).
 */

#include "package.h"

#include "../../drivers/atapi.h"
#include "../../drivers/usb.h"
#include "../../drivers/floppy.h"
#include "../../drivers/serial.h"
#include "../fs/crc32.h"
#include "../fs/fat.h"
#include "../fs/fat12.h"
#include "../fs/iso9660.h"
#include "../fs/gemfs.h"
#include "../fs/disk_work.h"
#include "../gui/topbar/topbar.h"
#include "../include/boot_layout.h"
#include "../include/heap.h"
#include "../process.h"
#include "gpk.h"
#include <gemos/syscall_abi.h>
#include <stddef.h>
#include <string.h>

#define APPS_DIR "/Apps"
#define INFO_FILE "PACKAGE.INF"
#define MAX_MENU_APPS 8
/* as big as a floppy holds: the install floppy (and the install CD, which
 * starts it) has no room for a bigger kernel either */
#define MAX_PACKAGE_SIZE (FLOPPY_SECTORS * FLOPPY_SECTOR_SIZE)

/* -- checks ------------------------------------------------------------------ */

static int has_char(const char *text, char c) {
  for (; *text != '\0'; ++text) {
    if (*text == c) {
      return 1;
    }
  }
  return 0;
}

/* Length of a NUL-padded field, at most max */
static size_t field_length(const char *field, size_t max) {
  size_t length = 0;

  while (length < max && field[length] != '\0') {
    ++length;
  }
  return length;
}

/* Text of at most size - 1 bytes, NUL-terminated inside the field, with
 * only the characters allowed. */
static int field_ok(const char *field, size_t size, const char *allowed) {
  size_t length = 0;

  while (length < size && field[length] != '\0') {
    char c = field[length];
    int ok = c >= 0x20 && c < 0x7F;

    if (ok && allowed != NULL) {
      ok = (c >= '0' && c <= '9') || has_char(allowed, c);
    }
    if (!ok) {
      return 0;
    }
    ++length;
  }
  return length > 0 && length < size;
}

#define NAME_CHARS "abcdefghijklmnopqrstuvwxyz-"
#define VERSION_CHARS                                                          \
  "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-+"

/* The header alone: enough to list a package. */
static int header_ok(const gpk_header_t *h) {
  if (memcmp(h->magic, GPK_MAGIC, 4) != 0 ||
      h->header_size != GPK_HEADER_SIZE ||
      h->total_size < GPK_HEADER_SIZE ||
      h->file_count == 0 || h->file_count > GPK_MAX_FILES ||
      !field_ok(h->name, sizeof(h->name), NAME_CHARS) ||
      !field_ok(h->title, sizeof(h->title), NULL) ||
      !field_ok(h->version, sizeof(h->version), VERSION_CHARS)) {
    return 0;
  }
  if (h->kind == GPK_KIND_SYSTEM) {
    return h->file_count == 1;
  }
  return h->kind == GPK_KIND_APP &&
         field_ok(h->program, sizeof(h->program), NULL);
}

static int ends_with_elf(const char *name) {
  size_t length = strlen(name);
  const char *end = name + length - 4;

  return length > 4 && end[0] == '.' && (end[1] | 0x20) == 'e' &&
         (end[2] | 0x20) == 'l' && (end[3] | 0x20) == 'f';
}

/* Everything: CRCs, the file table, what each kind must contain. */
static const char *package_check(const uint8_t *data, uint32_t size) {
  const gpk_header_t *h = (const gpk_header_t *)data;
  const gpk_entry_t *table = (const gpk_entry_t *)(data + GPK_HEADER_SIZE);
  uint32_t table_end;
  int program_found = 0;

  if (size < GPK_HEADER_SIZE || !header_ok(h) || h->total_size != size) {
    return "not a GemOS package";
  }
  if (crc32(data + GPK_CRC_START, size - GPK_CRC_START) != h->crc32) {
    return "the package is damaged (checksum)";
  }
  table_end = GPK_HEADER_SIZE + h->file_count * GPK_ENTRY_SIZE;
  if (table_end > size) {
    return "the file table is cut short";
  }
  for (uint32_t i = 0; i < h->file_count; ++i) {
    const gpk_entry_t *entry = &table[i];

    if (field_length(entry->name, sizeof(entry->name)) == sizeof(entry->name) ||
        !gemfs_name_valid(entry->name) ||
        strcmp(entry->name, INFO_FILE) == 0) {
      return "a file in the package has a bad name";
    }
    if (entry->offset < table_end || entry->offset > size ||
        entry->size > size - entry->offset) {
      return "a file in the package is outside it";
    }
    if (crc32(data + entry->offset, entry->size) != entry->crc32) {
      return "a file in the package is damaged (checksum)";
    }
    for (uint32_t j = 0; j < i; ++j) {
      if (strcmp(table[j].name, entry->name) == 0) {
        return "two files in the package have the same name";
      }
    }
    if (h->kind == GPK_KIND_APP && strcmp(entry->name, h->program) == 0 &&
        ends_with_elf(entry->name)) {
      program_found = 1;
    }
  }
  if (h->kind == GPK_KIND_APP && !program_found) {
    return "the package names no program it contains";
  }
  if (h->kind == GPK_KIND_SYSTEM) {
    const uint8_t *kernel = data + table[0].offset;
    uint32_t declared;

    if (strcmp(table[0].name, "KERNEL.BIN") != 0 ||
        table[0].size < GPK_HEADER_SIZE ||
        memcmp(kernel + KERNEL_HEADER_MAGIC_OFFSET, "GEMK", 4) != 0) {
      return "the system package holds no GemOS kernel";
    }
    memcpy(&declared, kernel + KERNEL_HEADER_SIZE_OFFSET, sizeof(declared));
    if (declared != table[0].size ||
        strncmp((const char *)kernel + KERNEL_HEADER_VERSION_OFFSET,
                h->version, KERNEL_VERSION_MAX) != 0) {
      return "the kernel in the package is not the one it describes";
    }
  }
  return NULL;
}

static void copy_field(char *dst, size_t size, const char *src) {
  size_t length = field_length(src, size - 1);

  memcpy(dst, src, length);
  dst[length] = '\0';
}

static void info_from_header(gemos_package_info_t *info,
                             const gpk_header_t *h) {
  copy_field(info->name, sizeof(info->name), h->name);
  copy_field(info->title, sizeof(info->title), h->title);
  copy_field(info->version, sizeof(info->version), h->version);
  info->kind = h->kind;
  info->valid = 1;
  info->size = h->total_size;
}

/* -- the Apps menu ----------------------------------------------------------- */

typedef struct {
  char name[16];
  char path[GEMFS_PATH_MAX];
  int menu_item;
} menu_app_t;

static menu_app_t menu_apps[MAX_MENU_APPS];
static int menu_app_count;

static void start_menu_app(const void *data) {
  const char *path = data;
  int pid = process_spawn_user_from_file(path);
  serial_print(pid >= 0 ? "[PKG] Started " : "[PKG] Could not start ");
  serial_print(path);
  serial_print("\n");
}

static void open_menu_app(int slot) {
  if (slot < menu_app_count) {
    const char *path = menu_apps[slot].path;
    (void)disk_work_submit(start_menu_app, path, strlen(path) + 1U);
  }
}

/* menu items take a function without arguments: one per slot */
static void open_app_0(void) { open_menu_app(0); }
static void open_app_1(void) { open_menu_app(1); }
static void open_app_2(void) { open_menu_app(2); }
static void open_app_3(void) { open_menu_app(3); }
static void open_app_4(void) { open_menu_app(4); }
static void open_app_5(void) { open_menu_app(5); }
static void open_app_6(void) { open_menu_app(6); }
static void open_app_7(void) { open_menu_app(7); }

static void (*const open_app[MAX_MENU_APPS])(void) = {
    open_app_0, open_app_1, open_app_2, open_app_3,
    open_app_4, open_app_5, open_app_6, open_app_7};

/* Add an installed app to the Apps menu, or update its entry. */
static void menu_put_app(const gpk_header_t *h) {
  menu_app_t *app = NULL;
  size_t length;

  for (int i = 0; i < menu_app_count; ++i) {
    if (strcmp(menu_apps[i].name, h->name) == 0) {
      app = &menu_apps[i];
    }
  }
  if (app == NULL) {
    if (menu_app_count >= MAX_MENU_APPS) {
      serial_print("[PKG] The Apps menu is full: ");
      serial_print(h->name);
      serial_print(" is not in it\n");
      return;
    }
    app = &menu_apps[menu_app_count];
    app->menu_item = shell_add_app(h->name, h->title, open_app[menu_app_count]);
    if (app->menu_item < 0) {
      return;
    }
    ++menu_app_count;
  } else {
    shell_rename_app(app->menu_item, h->title);
  }
  copy_field(app->name, sizeof(app->name), h->name);
  strcpy(app->path, APPS_DIR "/");
  length = strlen(app->path);
  copy_field(app->path + length, sizeof(app->path) - length, h->name);
  length = strlen(app->path);
  app->path[length++] = '/';
  copy_field(app->path + length, sizeof(app->path) - length, h->program);
}

/* -- installed --------------------------------------------------------------- */

typedef struct {
  char names[GEMOS_PACKAGE_LIST_MAX][GEMFS_NAME_MAX + 1];
  uint32_t count;
} app_dirs_t;

static void collect_dir(void *ctx, const gemfs_entry_t *entry) {
  app_dirs_t *dirs = (app_dirs_t *)ctx;
  size_t length = strlen(entry->name);

  if (entry->type != GEMFS_TYPE_DIR || dirs->count >= GEMOS_PACKAGE_LIST_MAX ||
      (length > 4 && strcmp(entry->name + length - 4, ".new") == 0)) {
    return; /* .new: an install that did not finish */
  }
  memcpy(dirs->names[dirs->count++], entry->name, length + 1);
}

static int header_sink(void *ctx, uint32_t offset, const void *src,
                       uint32_t len) {
  uint8_t *header = (uint8_t *)ctx;

  if (offset < GPK_HEADER_SIZE) {
    if (len > GPK_HEADER_SIZE - offset) {
      len = GPK_HEADER_SIZE - offset;
    }
    memcpy(header + offset, src, len);
  }
  return 0;
}

/* The header of an installed app from /Apps/<dir>/PACKAGE.INF */
static int read_installed(const char *dir, gpk_header_t *h) {
  char path[GEMFS_PATH_MAX];
  size_t length = strlen(APPS_DIR) + 1 + strlen(dir) + 1 + strlen(INFO_FILE);

  if (length >= sizeof(path)) {
    return 0;
  }
  strcpy(path, APPS_DIR "/");
  strcat(path, dir);
  strcat(path, "/" INFO_FILE);
  memset(h, 0, sizeof(*h));
  return gemfs_read_file(path, GPK_HEADER_SIZE, header_sink, h) ==
             (int)GPK_HEADER_SIZE &&
         header_ok(h) && h->kind == GPK_KIND_APP && strcmp(h->name, dir) == 0;
}

/* The installed apps' headers, or NULL (no memory). */
static gpk_header_t *installed_apps(uint32_t *count) {
  app_dirs_t *dirs = (app_dirs_t *)kalloc(sizeof(app_dirs_t));
  gpk_header_t *headers;

  *count = 0;
  if (dirs == NULL) {
    return NULL;
  }
  dirs->count = 0;
  gemfs_list(APPS_DIR, collect_dir, dirs, NULL);
  headers = (gpk_header_t *)kalloc(sizeof(gpk_header_t) *
                                   (dirs->count ? dirs->count : 1U));
  if (headers != NULL) {
    for (uint32_t i = 0; i < dirs->count; ++i) {
      if (read_installed(dirs->names[i], &headers[*count])) {
        ++*count;
      }
    }
  }
  kfree(dirs);
  return headers;
}

void package_init(void) {
  uint32_t count;
  gpk_header_t *apps;

  if (!gemfs_available()) {
    return;
  }
  apps = installed_apps(&count);
  if (apps == NULL) {
    return;
  }
  for (uint32_t i = 0; i < count; ++i) {
    menu_put_app(&apps[i]);
  }
  kfree(apps);
  serial_print("[PKG] Installed apps: ");
  serial_print_dec(count);
  serial_print("\n");
}

int package_list_installed(gemos_package_info_t *out, uint32_t max) {
  uint32_t count = 0;
  gpk_header_t *apps;

  if (max > 0U) {
    memset(&out[0], 0, sizeof(out[0]));
    copy_field(out[0].name, sizeof(out[0].name), "gemos");
    copy_field(out[0].title, sizeof(out[0].title), "GemOS");
    memcpy(out[0].version, gemos_kernel_version,
           sizeof(out[0].version) - 1U);
    out[0].version[sizeof(out[0].version) - 1U] = '\0';
    out[0].kind = GEMOS_PACKAGE_SYSTEM;
    out[0].valid = 1;
  }
  if (!gemfs_available()) {
    return 1;
  }
  apps = installed_apps(&count);
  if (apps == NULL) {
    return GEMOS_ERR_TOO_BIG;
  }
  for (uint32_t i = 0; i < count && i + 1U < max; ++i) {
    memset(&out[i + 1U], 0, sizeof(out[0]));
    info_from_header(&out[i + 1U], &apps[i]);
  }
  kfree(apps);
  return (int)(count + 1U);
}

/* -- the floppy and the CD -------------------------------------------------- */

/* A file on any of them: the error codes of the floppy (FLOPPY_ERR_*),
 * FAT12 (FAT12_ERR_*), the CD drive (ATAPI_ERR_*), ISO 9660 (ISO_ERR_*),
 * USB (USB_ERR_*) and FAT (FAT_ERR_*) do not overlap. */
typedef struct {
  char name[GEMOS_PACKAGE_FILE_MAX];
  uint32_t size;
  fat12_file_t fat;
  iso_file_t iso;
  fat_file_t usb;
} medium_file_t;

static const char *medium_name(uint32_t source) {
  return source == GEMOS_PACKAGE_USB  ? "USB"
         : source == GEMOS_PACKAGE_CD ? "CD"
                                      : "Floppy";
}

static int medium_status(int error) {
  switch (error) {
  case FLOPPY_ERR_NO_DRIVE:
  case FLOPPY_ERR_NO_DISK:
  case ATAPI_ERR_NO_DRIVE:
  case ATAPI_ERR_NO_DISC:
  case USB_ERR_NO_CONTROLLER:
  case USB_ERR_NO_DEVICE:
  case USB_ERR_UNSUPPORTED:
    return GEMOS_ERR_NO_DISK;
  case FLOPPY_ERR_BUSY:
  case ATAPI_ERR_BUSY:
  case USB_ERR_BUSY:
    return GEMOS_ERR_BUSY;
  case FAT12_ERR_FORMAT:
  case FAT12_ERR_CORRUPT:
  case ISO_ERR_FORMAT:
  case FAT_ERR_FORMAT:
  case FAT_ERR_CORRUPT:
    return GEMOS_ERR_FORMAT;
  case FAT12_ERR_NOENT:
  case ISO_ERR_NOENT:
  case FAT_ERR_NOENT:
    return GEMOS_ERR_NOENT;
  case FAT12_ERR_NOMEM:
  case ISO_ERR_NOMEM:
  case FAT_ERR_NOMEM:
    return GEMOS_ERR_TOO_BIG;
  default:
    return GEMOS_ERR_IO;
  }
}

static const char *medium_problem(uint32_t source, int error) {
  if (source == GEMOS_PACKAGE_CD) {
    return iso_error(error);
  }
  if (source == GEMOS_PACKAGE_USB) {
    switch (error) {
    case FAT_ERR_FORMAT: return "no FAT file system on the USB stick";
    case FAT_ERR_CORRUPT: return "the FAT file system is damaged";
    case FAT_ERR_NOENT: return "no such file on the USB stick";
    case FAT_ERR_NOMEM: return "no memory";
    default: return usb_error(error);
    }
  }
  switch (error) {
  case FAT12_ERR_FORMAT: return "no FAT12 file system on the floppy";
  case FAT12_ERR_CORRUPT: return "the FAT12 file system is damaged";
  case FAT12_ERR_NOENT: return "no such file on the floppy";
  case FAT12_ERR_NOMEM: return "no memory";
  default: return floppy_error(error);
  }
}

static void medium_log(uint32_t source, const char *what, int error) {
  serial_print("[PKG] ");
  serial_print(what != NULL ? what : medium_name(source));
  serial_print(": ");
  serial_print(medium_problem(source, error));
  serial_print("\n");
}

static int medium_open(uint32_t source) {
  int result;

  if (source == GEMOS_PACKAGE_CD) {
    result = iso_open(NULL);
  } else if (source == GEMOS_PACKAGE_USB) {
    result = usb_disk_begin();
    if (result == USB_OK) {
      result = fat_mount(usb_disk_read, usb_disk_sectors());
      if (result != FAT_OK) {
        usb_disk_end();
      }
    }
  } else {
    result = floppy_begin();
    if (result == FLOPPY_OK) {
      result = fat12_mount();
      if (result != FAT12_OK) {
        floppy_end();
      }
    }
  }
  if (result != 0) {
    medium_log(source, NULL, result);
  }
  return result;
}

static void medium_close(uint32_t source) {
  if (source == GEMOS_PACKAGE_CD) {
    iso_close();
  } else if (source == GEMOS_PACKAGE_USB) {
    fat_unmount();
    usb_disk_end();
  } else {
    fat12_unmount();
    floppy_end();
  }
}

typedef struct {
  medium_file_t files[GEMOS_PACKAGE_LIST_MAX];
  uint32_t count;
} medium_files_t;

static int is_package_name(const char *name) {
  size_t length = strlen(name);
  const char *ext = name + length - 4;

  return length > 4 && length < GEMOS_PACKAGE_FILE_MAX && ext[0] == '.' &&
         (ext[1] | 0x20) == 'g' && (ext[2] | 0x20) == 'p' &&
         (ext[3] | 0x20) == 'k';
}

static medium_file_t *next_file(medium_files_t *list, const char *name,
                                uint32_t size) {
  medium_file_t *file;

  if (!is_package_name(name) || list->count >= GEMOS_PACKAGE_LIST_MAX) {
    return NULL;
  }
  file = &list->files[list->count++];
  memset(file, 0, sizeof(*file));
  strcpy(file->name, name);
  file->size = size;
  return file;
}

static void collect_floppy(void *ctx, const fat12_file_t *found) {
  medium_file_t *file = next_file((medium_files_t *)ctx, found->name,
                                  found->size);

  if (file != NULL) {
    file->fat = *found;
  }
}

static void collect_usb(void *ctx, const fat_file_t *found) {
  medium_file_t *file = next_file((medium_files_t *)ctx, found->name,
                                  found->size);

  if (file != NULL) {
    file->usb = *found;
  }
}

static void collect_cd(void *ctx, const iso_file_t *found) {
  medium_file_t *file = next_file((medium_files_t *)ctx, found->name,
                                  found->size);

  if (file != NULL) {
    file->iso = *found;
  }
}

static int medium_list(uint32_t source, medium_files_t *list) {
  list->count = 0;
  return source == GEMOS_PACKAGE_USB  ? fat_list(collect_usb, list)
         : source == GEMOS_PACKAGE_CD ? iso_list(collect_cd, list)
                                      : fat12_list(collect_floppy, list);
}

static int medium_find(uint32_t source, const char *name,
                       medium_file_t *file) {
  int result;

  memset(file, 0, sizeof(*file));
  if (source == GEMOS_PACKAGE_CD) {
    result = iso_find(name, &file->iso);
    file->size = file->iso.size;
  } else if (source == GEMOS_PACKAGE_USB) {
    result = fat_find(name, &file->usb);
    file->size = file->usb.size;
  } else {
    result = fat12_find(name, &file->fat);
    file->size = file->fat.size;
  }
  return result;
}

static int medium_read(uint32_t source, const medium_file_t *file, void *buf,
                       uint32_t len) {
  return source == GEMOS_PACKAGE_USB  ? fat_read(&file->usb, buf, len)
         : source == GEMOS_PACKAGE_CD ? iso_read(&file->iso, 0, buf, len)
                                      : fat12_read(&file->fat, buf, len);
}

int package_list_medium(uint32_t source, gemos_package_info_t *out,
                        uint32_t max) {
  medium_files_t *list = (medium_files_t *)kalloc(sizeof(medium_files_t));
  int result;

  if (list == NULL) {
    return GEMOS_ERR_TOO_BIG;
  }
  result = medium_open(source);
  if (result != 0) {
    kfree(list);
    return medium_status(result);
  }
  result = medium_list(source, list);
  for (uint32_t i = 0; i < list->count && result >= 0; ++i) {
    gpk_header_t h;
    int read = medium_read(source, &list->files[i], &h, sizeof(h));

    if (read < 0) {
      result = read;
      break;
    }
    if (i >= max) {
      continue;
    }
    memset(&out[i], 0, sizeof(out[i]));
    copy_field(out[i].file, sizeof(out[i].file), list->files[i].name);
    out[i].size = list->files[i].size;
    out[i].source = (uint8_t)source;
    if (read == (int)sizeof(h) && header_ok(&h) &&
        h.total_size == list->files[i].size) {
      info_from_header(&out[i], &h);
    }
  }
  medium_close(source);
  if (result < 0) {
    medium_log(source, NULL, result);
    kfree(list);
    return medium_status(result);
  }
  serial_print("[PKG] ");
  serial_print(medium_name(source));
  serial_print(": ");
  serial_print_dec(list->count);
  serial_print(" package file(s)\n");
  result = (int)list->count;
  kfree(list);
  return result;
}

/* -- installing -------------------------------------------------------------- */

static int join(char *out, const char *a, const char *b) {
  size_t la = strlen(a);
  size_t lb = strlen(b);

  if (la + 1 + lb >= GEMFS_PATH_MAX) {
    return 0;
  }
  memcpy(out, a, la);
  out[la] = '/';
  memcpy(out + la + 1, b, lb + 1);
  return 1;
}

static int gemfs_status(int error) {
  switch (error) {
  case GEMFS_OK: return GEMOS_OK;
  case GEMFS_ERR_NOFS: return GEMOS_ERR_NOFS;
  case GEMFS_ERR_NOSPC:
  case GEMFS_ERR_TOOBIG: return GEMOS_ERR_TOO_BIG;
  case GEMFS_ERR_NOBOOT: return GEMOS_ERR_DENIED;
  case GEMFS_ERR_IO: return GEMOS_ERR_IO;
  default: return GEMOS_ERR_INVAL;
  }
}

static int install_failed(const char *what, int error) {
  serial_print("[PKG] Install failed: ");
  serial_print(what);
  serial_print(": ");
  serial_print(gemfs_error(error));
  serial_print("\n");
  return gemfs_status(error);
}

static int install_app(const uint8_t *data) {
  const gpk_header_t *h = (const gpk_header_t *)data;
  const gpk_entry_t *table = (const gpk_entry_t *)(data + GPK_HEADER_SIZE);
  char dir[GEMFS_PATH_MAX];
  char fresh[GEMFS_PATH_MAX];
  char path[GEMFS_PATH_MAX];
  char fresh_name[GEMFS_NAME_MAX + 1];
  int result;

  if (!join(dir, APPS_DIR, h->name)) {
    return GEMOS_ERR_INVAL;
  }
  strcpy(fresh_name, h->name);
  strcat(fresh_name, ".new");
  if (!join(fresh, APPS_DIR, fresh_name)) {
    return GEMOS_ERR_INVAL;
  }
  result = gemfs_mkdir(APPS_DIR);
  if (result != GEMFS_OK && result != GEMFS_ERR_EXIST) {
    return install_failed(APPS_DIR, result);
  }
  result = gemfs_delete(fresh); /* left by an install that stopped */
  if (result != GEMFS_OK && result != GEMFS_ERR_NOENT) {
    return install_failed(fresh, result);
  }
  result = gemfs_mkdir(fresh);
  for (uint32_t i = 0; i < h->file_count && result == GEMFS_OK; ++i) {
    if (!join(path, fresh, table[i].name)) {
      result = GEMFS_ERR_NAME;
      break;
    }
    result = gemfs_write(path, data + table[i].offset, table[i].size,
                         GEMFS_FLAG_SYSTEM, 0);
    result = result < 0 ? result : GEMFS_OK;
  }
  if (result == GEMFS_OK) {
    join(path, fresh, INFO_FILE);
    result = gemfs_write(path, data, GPK_HEADER_SIZE, GEMFS_FLAG_SYSTEM, 0);
    result = result < 0 ? result : GEMFS_OK;
  }
  if (result != GEMFS_OK) {
    gemfs_delete(fresh);
    return install_failed(fresh, result);
  }
  result = gemfs_delete(dir);
  if (result == GEMFS_OK || result == GEMFS_ERR_NOENT) {
    result = gemfs_rename(fresh, h->name);
  }
  if (result != GEMFS_OK) {
    return install_failed(dir, result);
  }
  menu_put_app(h);
  serial_print("[PKG] Installed ");
  serial_print(h->name);
  serial_print(" ");
  serial_print(h->version);
  serial_print(" in ");
  serial_print(dir);
  serial_print("\n");
  return GEMOS_OK;
}

static int wants_restart;
int package_wants_restart(void) { return wants_restart; }

static int install_system(const uint8_t *data) {
  const gpk_header_t *h = (const gpk_header_t *)data;
  const gpk_entry_t *kernel = (const gpk_entry_t *)(data + GPK_HEADER_SIZE);
  int result = gemfs_write_boot_kernel(data + kernel->offset, kernel->size);
  if (result >= 0) wants_restart = 1;

  if (result != GEMFS_OK) {
    return install_failed("the boot area", result);
  }
  serial_print("[PKG] Installed GemOS ");
  serial_print(h->version);
  serial_print(": ");
  serial_print_dec(kernel->size);
  serial_print(" bytes of kernel, used from the next start\n");
  return GEMOS_OK;
}

int package_install(uint32_t source, const char *file) {
  medium_file_t entry;
  uint8_t *data;
  const char *problem;
  int result;

  if (source != GEMOS_PACKAGE_FLOPPY && source != GEMOS_PACKAGE_CD &&
      source != GEMOS_PACKAGE_USB) {
    return GEMOS_ERR_INVAL;
  }
  result = medium_open(source);
  if (result != 0) {
    return medium_status(result);
  }
  result = medium_find(source, file, &entry);
  if (result == 0 &&
      (entry.size < GPK_HEADER_SIZE || entry.size > MAX_PACKAGE_SIZE)) {
    result = source == GEMOS_PACKAGE_USB  ? FAT_ERR_FORMAT
             : source == GEMOS_PACKAGE_CD ? ISO_ERR_FORMAT
                                          : FAT12_ERR_FORMAT;
  }
  data = result == 0 ? (uint8_t *)kalloc(entry.size) : NULL;
  if (result == 0 && data == NULL) {
    result = source == GEMOS_PACKAGE_USB  ? FAT_ERR_NOMEM
             : source == GEMOS_PACKAGE_CD ? ISO_ERR_NOMEM
                                          : FAT12_ERR_NOMEM;
  }
  if (result == 0) {
    result = medium_read(source, &entry, data, entry.size);
    result = result == (int)entry.size
                 ? 0
                 : (result < 0 ? result
                    : source == GEMOS_PACKAGE_USB ? FAT_ERR_CORRUPT
                    : source == GEMOS_PACKAGE_CD  ? ATAPI_ERR_IO
                                                  : FAT12_ERR_CORRUPT);
  }
  medium_close(source);
  if (result != 0) {
    serial_print("[PKG] Install failed: ");
    serial_print(file);
    serial_print(": ");
    serial_print(medium_problem(source, result));
    serial_print("\n");
    if (data != NULL) {
      kfree(data);
    }
    return medium_status(result);
  }

  problem = package_check(data, entry.size);
  if (problem != NULL) {
    serial_print("[PKG] Install failed: ");
    serial_print(file);
    serial_print(": ");
    serial_print(problem);
    serial_print("\n");
    kfree(data);
    return GEMOS_ERR_FORMAT;
  }
  result = ((const gpk_header_t *)data)->kind == GPK_KIND_SYSTEM
               ? install_system(data)
               : install_app(data);
  kfree(data);
  return result;
}
