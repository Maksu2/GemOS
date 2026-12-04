#include "round.h"
#include "ui_scale.h"
#include "../gfx/primitives.h"

#define MAX_RADIUS 19
#define MAX_CORNER (MAX_RADIUS * 2)

static uint8_t mask[MAX_RADIUS + 1][MAX_CORNER][MAX_CORNER];

extern void aa_blend_pixel(gfx_context_t *ctx, int x, int y, uint32_t color, uint8_t alpha);

void ui_round_init(void) {
  /* All radii are logical. Use 4×4 integer samples per physical edge pixel. */
  for (int r = 1; r <= MAX_RADIUS; ++r) {
    int physical = r * ui_scale;
    int center = physical * 8;
    for (int y = 0; y < physical; ++y) {
      for (int x = 0; x < physical; ++x) {
        unsigned hits = 0;
        for (int dy = 1; dy < 8; dy += 2) {
          for (int dx = 1; dx < 8; dx += 2) {
            int px = center - x * 8 - dx;
            int py = center - y * 8 - dy;
            hits += px * px + py * py <= center * center;
          }
        }
        mask[r][y][x] = (uint8_t)(hits * 255U / 16U);
      }
    }
  }
}

static rect_t corner(rect_t area, int radius, unsigned index) {
  return (rect_t){
      (area.x + ((index & 1U) ? area.w - radius : 0)) * ui_scale,
      (area.y + ((index & 2U) ? area.h - radius : 0)) * ui_scale,
      radius * ui_scale, radius * ui_scale};
}

static uint8_t coverage(int radius, rect_t c, unsigned index, int x, int y) {
  x -= c.x;
  y -= c.y;
  return mask[radius][(index & 2U) ? c.h - y - 1 : y]
                     [(index & 1U) ? c.w - x - 1 : x];
}

void ui_round_fill(gfx_context_t *ctx, rect_t area, int radius, uint32_t ink) {
  if (radius < 1 || radius > MAX_RADIUS || area.w < radius * 2 || area.h < radius * 2) {
    gfx_fill_rect(ctx, area.x, area.y, area.w, area.h, ink);
    return;
  }
  gfx_fill_rect(ctx, area.x + radius, area.y, area.w - 2 * radius, area.h, ink);
  gfx_fill_rect(ctx, area.x, area.y + radius, radius, area.h - 2 * radius, ink);
  gfx_fill_rect(ctx, area.x + area.w - radius, area.y + radius, radius, area.h - 2 * radius, ink);
  for (unsigned index = 0; index < 4U; ++index) {
    rect_t c = corner(area, radius, index), clip;
    if (!rect_intersect(&c, &ctx->clip_rect, &clip)) continue;
    for (int y = clip.y; y < clip.y + clip.h; ++y) {
      for (int x = clip.x; x < clip.x + clip.w; ++x) {
        uint8_t alpha = coverage(radius, c, index, x, y);
        if (alpha) aa_blend_pixel(ctx, x, y, ink, alpha);
      }
    }
  }
}

void ui_window_capture(gfx_context_t *ctx, rect_t area, ui_window_corners_t *saved) {
  for (unsigned index = 0; index < 4U; ++index) {
    rect_t c = corner(area, UI_WINDOW_RADIUS, index), clip;
    if (!rect_intersect(&c, &ctx->clip_rect, &clip)) continue;
    for (int y = clip.y; y < clip.y + clip.h; ++y) {
      for (int x = clip.x; x < clip.x + clip.w; ++x) {
        if (coverage(UI_WINDOW_RADIUS, c, index, x, y) != 255)
          saved->pixels[index][y - c.y][x - c.x] = ctx->framebuffer[y * (ctx->pitch / 4U) + x];
      }
    }
  }
}

void ui_window_finish(gfx_context_t *ctx, rect_t area, const ui_window_corners_t *saved, uint32_t edge) {
  for (unsigned index = 0; index < 4U; ++index) {
    rect_t c = corner(area, UI_WINDOW_RADIUS, index), clip;
    if (!rect_intersect(&c, &ctx->clip_rect, &clip)) continue;
    for (int y = clip.y; y < clip.y + clip.h; ++y) {
      for (int x = clip.x; x < clip.x + clip.w; ++x) {
        uint8_t alpha = coverage(UI_WINDOW_RADIUS, c, index, x, y);
        int dx = (index & 1U) ? c.x + c.w - x - 1 : x - c.x;
        int dy = (index & 2U) ? c.y + c.h - y - 1 : y - c.y;
        int inset = ui_scale;
        uint8_t inner = dx < inset || dy < inset ? 0 :
                        mask[UI_WINDOW_RADIUS - 1][dy - inset][dx - inset];
        if (inner < 255) aa_blend_pixel(ctx, x, y, edge, (uint8_t)(255 - inner));
        if (alpha != 255) {
          uint32_t *pixel = ctx->framebuffer + y * (ctx->pitch / 4U) + x;
          uint32_t foreground = *pixel;
          *pixel = saved->pixels[index][y - c.y][x - c.x];
          if (alpha) aa_blend_pixel(ctx, x, y, foreground, alpha);
        }
      }
    }
  }
}
