#include "paint.h"
#include "../../kernel/app/app_manager.h"
#include "../../kernel/gfx/icons.h"
#include "../../kernel/process.h"

extern uint8_t _binary_paint_image_bin_start[];
extern uint8_t _binary_paint_image_bin_end[];

int paint_launch(const char *path) {
  return process_spawn_user_image_with_arg("PAINT.ELF", _binary_paint_image_bin_start,
      (size_t)(_binary_paint_image_bin_end - _binary_paint_image_bin_start), path);
}

static void paint_open(void) { (void)paint_launch(NULL); }

void paint_init(void) {
  static app_t paint = {.name = "Paint", .icon = &icon_paint, .open = paint_open};
  app_register(&paint);
}
