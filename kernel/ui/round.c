#include "round.h"
#include "palette.h"
#include "ui_scale.h"
#include "../gfx/primitives.h"
#include "../include/heap.h"
#include <stddef.h>

#define MAX_RADIUS 19
#define MAX_CORNER (MAX_RADIUS * 2)

static uint8_t mask[MAX_RADIUS + 1][MAX_CORNER][MAX_CORNER];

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

void ui_round_part(gfx_context_t *ctx, rect_t area, int radius, unsigned corners, uint32_t ink) {
  ink = ui_color(ink);
  if (radius > MAX_RADIUS) radius = MAX_RADIUS;
  if (radius > area.w / 2) radius = area.w / 2;
  if (radius > area.h / 2) radius = area.h / 2;
  if (radius < 1) {
    gfx_fill_rect(ctx, area.x, area.y, area.w, area.h, ink);
    return;
  }
  gfx_fill_rect(ctx, area.x + radius, area.y, area.w - 2 * radius, area.h, ink);
  gfx_fill_rect(ctx, area.x, area.y + radius, radius, area.h - 2 * radius, ink);
  gfx_fill_rect(ctx, area.x + area.w - radius, area.y + radius, radius, area.h - 2 * radius, ink);
  for (unsigned index = 0; index < 4U; ++index) {
    rect_t c = corner(area, radius, index), clip;
    if (!rect_intersect(&c, &ctx->clip_rect, &clip)) continue;
    bool square = !(corners & 1U << index);
    for (int y = clip.y; y < clip.y + clip.h; ++y) {
      uint32_t *row = ctx->framebuffer + y * (int)(ctx->pitch / 4U);
      for (int x = clip.x; x < clip.x + clip.w; ++x) {
        uint8_t alpha = square ? 255 : coverage(radius, c, index, x, y);
        if (alpha == 255) row[x] = ink;
        else if (alpha) row[x] = gfx_blend(row[x], ink, alpha);
      }
    }
  }
}

void ui_round_fill(gfx_context_t *ctx, rect_t area, int radius, uint32_t ink) {
  ui_round_part(ctx, area, radius, 15U, ink);
}

void ui_round_veil(gfx_context_t *ctx, rect_t area, int radius, uint32_t ink, uint8_t alpha) {
  rect_t box = {area.x * ui_scale, area.y * ui_scale, area.w * ui_scale, area.h * ui_scale}, clip;
  if (!rect_intersect(&box, &ctx->clip_rect, &clip)) return;
  ink = ui_color(ink);
  int r = radius * ui_scale;
  for (int y = clip.y; y < clip.y + clip.h; ++y) {
    int down = y - box.y < box.y + box.h - 1 - y ? y - box.y : box.y + box.h - 1 - y;
    uint32_t *row = ctx->framebuffer + y * (int)(ctx->pitch / 4U);
    for (int x = clip.x; x < clip.x + clip.w; ++x) {
      int in = x - box.x < box.x + box.w - 1 - x ? x - box.x : box.x + box.w - 1 - x;
      uint32_t a = alpha;
      if (down < r && in < r) a = a * mask[radius][down][in] / 255U;
      if (a) row[x] = gfx_blend(row[x], ink, a);
    }
  }
}

void ui_round_ring(gfx_context_t *ctx, rect_t area, int radius, int width, uint32_t ink) {
  ink = ui_color(ink);
  if (radius > MAX_RADIUS) radius = MAX_RADIUS;
  if (radius > area.w / 2) radius = area.w / 2;
  if (radius > area.h / 2) radius = area.h / 2;
  if (radius <= width) radius = width + 1;
  gfx_fill_rect(ctx, area.x + radius, area.y, area.w - 2 * radius, width, ink);
  gfx_fill_rect(ctx, area.x + radius, area.y + area.h - width, area.w - 2 * radius, width, ink);
  gfx_fill_rect(ctx, area.x, area.y + radius, width, area.h - 2 * radius, ink);
  gfx_fill_rect(ctx, area.x + area.w - width, area.y + radius, width, area.h - 2 * radius, ink);
  int inset = width * ui_scale;
  for (unsigned index = 0; index < 4U; ++index) {
    rect_t c = corner(area, radius, index), clip;
    if (!rect_intersect(&c, &ctx->clip_rect, &clip)) continue;
    for (int y = clip.y; y < clip.y + clip.h; ++y) {
      int dy = index & 2U ? c.y + c.h - 1 - y : y - c.y;
      uint32_t *row = ctx->framebuffer + y * (int)(ctx->pitch / 4U);
      for (int x = clip.x; x < clip.x + clip.w; ++x) {
        int dx = index & 1U ? c.x + c.w - 1 - x : x - c.x;
        int inner = dx < inset || dy < inset ? 0 : mask[radius - width][dy - inset][dx - inset];
        int alpha = mask[radius][dy][dx] - inner;
        if (alpha > 0) row[x] = gfx_blend(row[x], ink, (uint32_t)alpha);
      }
    }
  }
}

/* ---- shadows ---- */

/* alpha: 1.6 times what docs/design gives, as the mock-ups do, of 255 */
const ui_shadow_t ui_shadow_window = {32, 12, 122}, ui_shadow_back = {18, 5, 78};
const ui_shadow_t ui_shadow_menu = {22, 8, 139}, ui_shadow_sheet = {40, 16, 163};
const ui_shadow_t ui_shadow_start = {46, 18, 147}, ui_shadow_dock = {20, 7, 106};
const ui_shadow_t ui_shadow_knob = {4, 1, 90};

/* The darkness near a corner depends only on the distances to the two edges
 * that meet there; further in it is the same everywhere. So one square
 * twice as large as the reach serves every box with that radius. */
typedef struct {
  const ui_shadow_t *shadow;
  int radius;
  uint8_t *tile;
} shade_t;
static shade_t shades[12];

static int root(uint32_t v) {
  uint32_t r = 0, bit = 1U << 30;
  while (bit > v) bit >>= 2;
  for (; bit; bit >>= 2) {
    if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
    else r >>= 1;
  }
  return (int)r;
}

static const uint8_t *shade_of(const ui_shadow_t *shadow, int radius) {
  shade_t *slot = NULL;
  for (unsigned i = 0; i < sizeof(shades) / sizeof(shades[0]); ++i) {
    if (shades[i].tile && shades[i].shadow == shadow && shades[i].radius == radius)
      return shades[i].tile;
    if (!shades[i].tile && !slot) slot = &shades[i];
  }
  int z = shadow->reach * ui_scale, n = 2 * z, r = radius * ui_scale * 16;
  if (!slot || !(slot->tile = kalloc((size_t)n * n))) return NULL;
  slot->shadow = shadow;
  slot->radius = radius;
  for (int y = 0; y < n; ++y) {
    for (int x = 0; x < n; ++x) { /* from the outer corner; 1/16 pixel */
      int u = (z - x) * 16 - 8 + r, v = (z - y) * 16 - 8 + r;
      int a = u > 0 ? u : 0, b = v > 0 ? v : 0, m = u > v ? u : v;
      int d = root((uint32_t)(a * a + b * b)) + (m < 0 ? m : 0) - r, f = 0;
      if (d < z * 16) f = (z * 16 - d) * 256 / (2 * z * 16);
      if (f > 256) f = 256;
      slot->tile[y * n + x] = (uint8_t)(((f * f >> 8) * (768 - 2 * f) >> 8) * shadow->alpha >> 8);
    }
  }
  return slot->tile;
}

rect_t ui_shadow_bounds(rect_t area, const ui_shadow_t *shadow) {
  int up = shadow->reach > shadow->drop ? shadow->reach - shadow->drop : 0;
  return (rect_t){area.x - shadow->reach, area.y - up, area.w + 2 * shadow->reach,
                  area.h + up + shadow->reach + shadow->drop};
}

void ui_shadow(gfx_context_t *ctx, rect_t area, int radius, const ui_shadow_t *shadow) {
  rect_t bounds = ui_shadow_bounds(area, shadow), clip;
  rect_t box = {bounds.x * ui_scale, bounds.y * ui_scale, bounds.w * ui_scale, bounds.h * ui_scale};
  if (!rect_intersect(&box, &ctx->clip_rect, &clip)) return;
  const uint8_t *tile = shade_of(shadow, radius);
  if (!tile) return;
  uint32_t ink = ui_color(UI_SHADE);
  int n = 2 * shadow->reach * ui_scale;
  int left = (area.x - shadow->reach) * ui_scale, w = (area.w + 2 * shadow->reach) * ui_scale;
  int top = (area.y + shadow->drop - shadow->reach) * ui_scale;
  int h = (area.h + 2 * shadow->reach) * ui_scale;
  int ax = area.x * ui_scale, ay = area.y * ui_scale, aw = area.w * ui_scale, ah = area.h * ui_scale;
  int r = radius * ui_scale;
  for (int y = clip.y; y < clip.y + clip.h; ++y) {
    int down = y - top < top + h - 1 - y ? y - top : top + h - 1 - y;
    if (down < 0) continue;
    if (down >= n) down = n - 1;
    const uint8_t *line = tile + down * n;
    uint32_t *row = ctx->framebuffer + y * (int)(ctx->pitch / 4U);
    /* what the box itself will cover in this row */
    int from = 0, to = 0;
    if (y >= ay && y < ay + ah) {
      int in = y < ay + r || y >= ay + ah - r ? r : 0;
      from = ax + in;
      to = ax + aw - in;
    }
    for (int x = clip.x; x < clip.x + clip.w; ++x) {
      if (x == from && to > from) { x = to - 1; continue; }
      if (x > from && x < to) { x = to - 1; continue; }
      int across = x - left < left + w - 1 - x ? x - left : left + w - 1 - x;
      uint32_t a = line[across < n ? across : n - 1];
      if (a) row[x] = gfx_blend(row[x], ink, a);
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
  edge = ui_color(edge);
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
