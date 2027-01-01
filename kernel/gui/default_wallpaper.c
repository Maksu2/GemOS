#include "default_wallpaper.h"
#include "../ui/palette.h"

/* The ground: one run of the system's colour from light above to deep
 * below, the steps between shades scattered so that none shows. */
void default_wallpaper_draw(gfx_context_t *ctx) {
  static const uint8_t order[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
  const rect_t r = ctx->clip_rect;
  uint32_t top = ui_color(UI_TOP), bottom = ui_color(UI_BOTTOM);
  int height = (int)ctx->height;
  for (int y = r.y; y < r.y + r.h; ++y) {
    uint32_t tone[4] = {0, 0, 0, 0};
    for (int shift = 0; shift <= 16; shift += 8) {
      int a = (int)(top >> shift & 255U), b = (int)(bottom >> shift & 255U);
      int level = a * 256 + (b - a) * 256 * y / height;
      for (int i = 0; i < 4; ++i)
        tone[i] |= (uint32_t)((level + order[(y & 3) * 4 + i] * 16 + 8) >> 8) << shift;
    }
    uint32_t *row = ctx->framebuffer + y * (int)(ctx->pitch / 4U);
    for (int x = r.x; x < r.x + r.w; ++x) row[x] = tone[x & 3];
  }
}
