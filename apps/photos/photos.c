#include "photos.h"
#include "../../kernel/app/app_manager.h"
#include "../../kernel/gfx/icons.h"
#include "../../kernel/process.h"
#include <gemos/wallpaper_abi.h>

extern uint8_t _binary_photos_image_bin_start[];
extern uint8_t _binary_photos_image_bin_end[];

static int launch(const char *program, const char *path) {
  return process_spawn_user_image_with_arg(program, _binary_photos_image_bin_start,
      (size_t)(_binary_photos_image_bin_end - _binary_photos_image_bin_start), path);
}

int photos_launch(const char *path) { return launch("PHOTOS.ELF", path); }

int photos_restore_wallpaper(const char *path) { return launch(GEMOS_WALLPAPER_WORKER, path); }

int photos_set_wallpaper(const char *path) { return launch(GEMOS_WALLPAPER_SETTER, path); }

static void photos_open(void) { (void)photos_launch(NULL); }

void photos_init(void) {
  static app_t photos = {.name = "Photos", .icon = &icon_photos, .open = photos_open};
  app_register(&photos);
}
