#include "wallpaper.h"
#include "../../apps/photos/photos.h"
#include "../../drivers/serial.h"
#include "../fs/gemfs.h"
#include "../include/gui_loop.h"
#include "../include/heap.h"
#include "../memory/paging.h"
#include "../scheduler.h"
#include "../syscall.h"
#include "desktop.h"
#include <gemos/canvas_abi.h>
#include <stdbool.h>
#include <string.h>

#define CONFIG_PATH "/Wallpaper.cfg"

static bool updating, configured, restore_allowed;
static int restore_pid;

static int config_sink(void *ctx, uint32_t offset, const void *data, uint32_t len) {
  memcpy((char *)ctx + offset, data, len);
  return 0;
}

void wallpaper_restore(void) {
  if (!gemfs_available()) {
    return;
  }
  char path[GEMFS_PATH_MAX + 1];
  int size = gemfs_read_file(CONFIG_PATH, sizeof(path), config_sink, path);
  if (size <= 0) {
    return;
  }
  configured = true;
  if ((uint32_t)size >= GEMFS_PATH_MAX) {
    serial_print("[WALLPAPER] Invalid saved path\n");
    return;
  }
  path[size] = '\0';
  if (path[0] != '/' || (int)strlen(path) != size) {
    serial_print("[WALLPAPER] Invalid saved path\n");
    return;
  }
  restore_pid = photos_restore_wallpaper(path);
  restore_allowed = restore_pid > 0;
  if (!restore_allowed) {
    serial_print("[WALLPAPER] Could not start image decoder\n");
  }
}

static int copy_scaled(const gemos_wallpaper_t *image, uint32_t *dst,
                       uint32_t width, uint32_t height) {
  /* Validate one bounded source range up front (including row padding).
   * Copy individual sampled rows while the caller's pages are still
   * mapped. No disk I/O or scheduling takes place in this part. */
  uint32_t source_row[GEMOS_CANVAS_MAX_WIDTH];
  for (uint32_t y = 0; y < height; ++y) {
    uint32_t sy = y * image->height / height;
    const uint32_t *src = image->pixels + sy * image->stride;
    if (width == image->width) {
      if (!copy_from_user(dst, src, width * sizeof(*dst))) {
        return GEMOS_ERR_FAULT;
      }
    } else {
      if (!copy_from_user(source_row, src, image->width * sizeof(*src))) {
        return GEMOS_ERR_FAULT;
      }
      uint32_t step = (image->width << 16) / width;
      for (uint32_t x = 0, at = 0; x < width; ++x, at += step) {
        dst[x] = source_row[at >> 16];
      }
    }
    dst += width;
  }
  return GEMOS_OK;
}

int wallpaper_apply(const gemos_wallpaper_t *image, const char *path) {
  if (updating) {
    return GEMOS_ERR_BUSY;
  }
  if (image->restore > 1 || (image->restore &&
      (!restore_allowed || scheduler_get_current_pid() != restore_pid))) {
    return GEMOS_ERR_DENIED;
  }
  if (path[0] != '/' || !image->pixels || !image->width || !image->height ||
      image->width > GEMOS_CANVAS_MAX_WIDTH || image->height > GEMOS_CANVAS_MAX_HEIGHT ||
      image->stride < image->width || image->stride > GEMOS_CANVAS_MAX_WIDTH) {
    return GEMOS_ERR_INVAL;
  }
  uint32_t size = ((image->height - 1) * image->stride + image->width) * 4U;
  if (!paging_is_user_range_mapped(paging_current_directory(),
                                   (uintptr_t)image->pixels, size, 0)) {
    return GEMOS_ERR_FAULT;
  }
  uint32_t width = image->width, height = image->height;
  if (width > GEMOS_WALLPAPER_MAX_WIDTH) {
    height = height * GEMOS_WALLPAPER_MAX_WIDTH / width;
    width = GEMOS_WALLPAPER_MAX_WIDTH;
  }
  if (height > GEMOS_WALLPAPER_MAX_HEIGHT) {
    width = width * GEMOS_WALLPAPER_MAX_HEIGHT / height;
    height = GEMOS_WALLPAPER_MAX_HEIGHT;
  }
  width = width ? width : 1;
  height = height ? height : 1;
  uint32_t *pixels = kalloc(width * height * sizeof(*pixels));
  if (!pixels) {
    return GEMOS_ERR_NOMEM;
  }
  int result = copy_scaled(image, pixels, width, height);
  if (result != GEMOS_OK) {
    kfree(pixels);
    return result;
  }
  /* If a drive write yields, a second change may not race the setting. */
  updating = true;
  if (!image->restore) {
    gemfs_stat_t stat;
    uint32_t length = strlen(path);
    if (gemfs_stat(path, &stat) != GEMFS_OK || stat.type != GEMFS_TYPE_FILE) {
      result = GEMOS_ERR_NOENT;
    } else if (gemfs_write(CONFIG_PATH, path, length, GEMFS_FLAG_SYSTEM, 0) != (int)length) {
      result = GEMOS_ERR_IO;
    }
  }
  if (result == GEMOS_OK) {
    configured = true;
    restore_allowed = false;
    desktop_set_wallpaper(pixels, width, height);
    serial_print(image->restore ? "[WALLPAPER] Restored\n" : "[WALLPAPER] Set and saved\n");
  } else {
    kfree(pixels);
  }
  updating = false;
  return result;
}

int wallpaper_clear(void) {
  if (updating) {
    return GEMOS_ERR_BUSY;
  }
  updating = true;
  int result = GEMOS_OK;
  if (configured && gemfs_write(CONFIG_PATH, "", 0, GEMFS_FLAG_SYSTEM, 0) != 0) {
    result = GEMOS_ERR_IO;
  }
  if (result == GEMOS_OK) {
    restore_allowed = false;
    configured = false;
    desktop_set_wallpaper(NULL, 0, 0);
    serial_print("[WALLPAPER] Default restored\n");
  }
  updating = false;
  return result;
}
