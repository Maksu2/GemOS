#include "photos.h"
#include "../../kernel/app/app_manager.h"
#include "../../kernel/gfx/icons.h"
#include "../../kernel/process.h"

extern uint8_t _binary_photos_image_bin_start[];
extern uint8_t _binary_photos_image_bin_end[];

int photos_launch(const char *path) {
  return process_spawn_user_image_with_arg("PHOTOS.ELF", _binary_photos_image_bin_start,
      (size_t)(_binary_photos_image_bin_end - _binary_photos_image_bin_start), path);
}

static void photos_open(void) { (void)photos_launch(NULL); }

void photos_init(void) {
  static app_t photos = {.name = "Photos", .icon = &icon_paint, .open = photos_open};
  app_register(&photos);
}
