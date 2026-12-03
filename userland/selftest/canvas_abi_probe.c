#include <gemos/canvas.h>

int32_t canvas_probe_bounds(int32_t handle) {
  uint32_t pixel = 0xffffffU;
  gemos_canvas_update_t update = {&pixel, 1, {-1, 0, 1, 1}};
  if (gemos_canvas_submit(handle, &update) != GEMOS_ERR_INVAL) return 1;
  update.rect = (gemos_canvas_rect_t){0, 0, 0x7fffffff, 1};
  if (gemos_canvas_submit(handle, &update) != GEMOS_ERR_INVAL) return 2;
  update.rect = (gemos_canvas_rect_t){0, 0, 2, 1};
  if (gemos_canvas_submit(handle, &update) != GEMOS_ERR_INVAL) return 3;
  update.rect = (gemos_canvas_rect_t){0, 0, 1, 1};
  if (gemos_canvas_submit(handle + 1000, &update) != GEMOS_ERR_INVAL) return 4;
  if (gemos_canvas_submit(handle, (void *)0x1000) != GEMOS_ERR_FAULT) return 5;

  /* First row maps to the last bytes of the user stack. The next row would
   * cross into its guard. Neither row may be published. */
  update.rect = (gemos_canvas_rect_t){0, 0, 1, 2};
  update.pixels = (const uint32_t *)0xbfffeffcU;
  if (gemos_canvas_submit(handle, &update) != GEMOS_ERR_FAULT) return 6;
  static const uint32_t read_only[2] = {0x45454545U, 0};
  gemos_canvas_text_t text = {(uint32_t *)read_only, 1, 2, 1, 0, 0, 13, 0, "x"};
  if (gemos_syscall1(SYS_canvas_text, (uintptr_t)&text) != GEMOS_ERR_FAULT) return 7;
  return 0;
}
