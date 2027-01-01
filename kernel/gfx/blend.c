#include "../gfx/primitives.h"
#include "../ui/palette.h"

/* One pixel of a colour over what is there; alpha 0..255. */
void aa_blend_pixel(gfx_context_t *ctx, int x, int y, uint32_t color, uint8_t alpha) {
  const rect_t *clip = &ctx->clip_rect;
  if (x < clip->x || y < clip->y || x >= clip->x + clip->w || y >= clip->y + clip->h) return;
  uint32_t *pixel = ctx->framebuffer + y * (int)(ctx->pitch / 4U) + x;
  *pixel = gfx_blend(*pixel, ui_color(color), alpha);
}
