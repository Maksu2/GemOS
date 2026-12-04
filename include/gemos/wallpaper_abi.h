#ifndef GEMOS_WALLPAPER_ABI_H
#define GEMOS_WALLPAPER_ABI_H

#include <stdint.h>

/* One user buffer of packed 0x00RRGGBB pixels. GemOS scales it down before
 * keeping a copy. path names the source image on GemFS for the next boot. */
#define GEMOS_WALLPAPER_MAX_WIDTH 640U
#define GEMOS_WALLPAPER_MAX_HEIGHT 480U
#define GEMOS_WALLPAPER_SETTER "SETWALL.ELF"
#define GEMOS_WALLPAPER_WORKER "WALLPAPER.ELF"

typedef struct {
  const uint32_t *pixels;
  uint32_t width, height, stride;
  const char *path;
  uint32_t restore; /* reserved for the kernel-spawned restore process */
} gemos_wallpaper_t;

#endif
