#include "icons.h"

#include "../include/heap.h"
#include "../ui/ui_scale.h"
#include "rect.h"
#include <stddef.h>
#include <string.h>

typedef struct {
  uint8_t x1, y1, x2, y2;
} stroke_t;

#define S(a, b, c, d) {a, b, c, d}

/* Drawn on a common 24-unit grid, with round line ends. At every size the
 * silhouettes stay distinct even when displayed in a single colour. */
static const stroke_t terminal[] = {
    S(5, 4, 19, 4), S(19, 4, 21, 6), S(21, 6, 21, 18),
    S(21, 18, 19, 20), S(19, 20, 5, 20), S(5, 20, 3, 18),
    S(3, 18, 3, 6), S(3, 6, 5, 4), S(7, 8, 11, 12),
    S(11, 12, 7, 16), S(13, 16, 17, 16),
};
static const stroke_t about[] = {
    S(8, 3, 16, 3), S(16, 3, 21, 8), S(21, 8, 21, 16), S(21, 16, 16, 21),
    S(16, 21, 8, 21), S(8, 21, 3, 16), S(3, 16, 3, 8), S(3, 8, 8, 3),
    S(12, 8, 12, 8), S(12, 12, 12, 16), S(10, 17, 14, 17),
};
#define PAGE S(6, 3, 14, 3), S(14, 3, 19, 8), S(19, 8, 19, 21), \
             S(19, 21, 5, 21), S(5, 21, 5, 4), S(5, 4, 6, 3), S(14, 3, 14, 8), S(14, 8, 19, 8)
static const stroke_t file[] = { PAGE };
static const stroke_t text[] = {
    PAGE, S(8, 11, 15, 11), S(8, 14, 15, 14), S(8, 17, 13, 17),
};
static const stroke_t rich[] = {
    PAGE, S(8, 18, 11, 10), S(11, 10, 12, 10), S(12, 10, 16, 18),
    S(9, 15, 14, 15),
};
static const stroke_t folder[] = {
    S(3, 19, 3, 7), S(3, 7, 5, 5), S(5, 5, 10, 5), S(10, 5, 12, 8),
    S(12, 8, 18, 8), S(18, 8, 20, 10), S(20, 10, 20, 13),
    S(3, 19, 6, 12), S(6, 12, 22, 12), S(22, 12, 19, 19), S(19, 19, 3, 19),
};
static const stroke_t package[] = {
    S(12, 3, 21, 7), S(21, 7, 21, 16), S(21, 16, 12, 21), S(12, 21, 3, 16),
    S(3, 16, 3, 7), S(3, 7, 12, 3), S(3, 7, 12, 12), S(12, 12, 21, 7),
    S(12, 12, 12, 21), S(8, 5, 17, 10),
};
static const stroke_t versions[] = {
    S(12, 2, 12, 12), S(8, 6, 12, 2), S(12, 2, 16, 6),
    S(3, 10, 7, 10), S(17, 10, 21, 10), S(21, 10, 19, 15),
    S(3, 10, 5, 15), S(5, 15, 5, 20), S(5, 20, 19, 20), S(19, 20, 19, 15),
    S(5, 15, 19, 15),
};
static const stroke_t floppy[] = {
    S(4, 3, 17, 3), S(17, 3, 21, 7), S(21, 7, 21, 21),
    S(21, 21, 3, 21), S(3, 21, 3, 4), S(3, 4, 4, 3),
    S(8, 3, 8, 9), S(8, 9, 15, 9), S(15, 9, 15, 3),
    S(7, 20, 7, 13), S(7, 13, 17, 13), S(17, 13, 17, 20),
};
static const stroke_t system[] = {
    S(7, 4, 17, 4), S(17, 4, 22, 10), S(22, 10, 12, 21),
    S(12, 21, 2, 10), S(2, 10, 7, 4), S(2, 10, 22, 10),
    S(9, 4, 8, 10), S(15, 4, 16, 10), S(8, 10, 12, 21), S(16, 10, 12, 21),
};
static const stroke_t setup[] = {
    S(12, 3, 12, 13), S(8, 9, 12, 13), S(12, 13, 16, 9),
    S(6, 13, 3, 16), S(3, 16, 3, 20), S(3, 20, 21, 20),
    S(21, 20, 21, 16), S(21, 16, 18, 13), S(7, 17, 8, 17), S(11, 17, 12, 17),
};
static const stroke_t disk[] = {
    S(6, 5, 18, 5), S(18, 5, 21, 14), S(21, 14, 21, 19),
    S(21, 19, 3, 19), S(3, 19, 3, 14), S(3, 14, 6, 5),
    S(3, 14, 21, 14), S(16, 17, 17, 17),
};
static const stroke_t cd[] = {
    S(8, 3, 16, 3), S(16, 3, 21, 8), S(21, 8, 21, 16), S(21, 16, 16, 21),
    S(16, 21, 8, 21), S(8, 21, 3, 16), S(3, 16, 3, 8), S(3, 8, 8, 3),
    S(12, 9, 15, 12), S(15, 12, 12, 15), S(12, 15, 9, 12), S(9, 12, 12, 9),
    S(15, 9, 18, 6),
};
static const stroke_t brush[] = {
    S(8, 14, 16, 5), S(16, 5, 20, 3), S(20, 3, 21, 4),
    S(21, 4, 19, 8), S(19, 8, 11, 17), S(11, 17, 8, 14),
    S(8, 14, 4, 15), S(4, 15, 3, 20), S(3, 20, 8, 20), S(8, 20, 11, 17),
    S(13, 21, 21, 21),
};
static const stroke_t photos[] = {
    S(6, 4, 21, 4), S(21, 4, 21, 17), S(21, 17, 6, 17), S(6, 17, 6, 4),
    S(3, 8, 3, 20), S(3, 20, 18, 20),
    S(7, 15, 11, 11), S(11, 11, 14, 14), S(14, 14, 17, 11), S(17, 11, 21, 15),
    S(16, 7, 17, 7),
};
static const stroke_t usb[] = {
    S(7, 8, 17, 8), S(17, 8, 17, 20), S(17, 20, 15, 22),
    S(15, 22, 9, 22), S(9, 22, 7, 20), S(7, 20, 7, 8),
    S(9, 8, 9, 3), S(9, 3, 15, 3), S(15, 3, 15, 8),
    S(11, 15, 13, 15),
};
static const stroke_t task[] = {
    S(5, 4, 19, 4), S(19, 4, 21, 6), S(21, 6, 21, 18),
    S(21, 18, 19, 20), S(19, 20, 5, 20), S(5, 20, 3, 18),
    S(3, 18, 3, 6), S(3, 6, 5, 4), S(6, 13, 9, 13), S(9, 13, 11, 8),
    S(11, 8, 14, 16), S(14, 16, 16, 12), S(16, 12, 18, 12),
};
static const stroke_t settings[] = {
    S(4, 6, 9, 6), S(13, 6, 20, 6), S(9, 4, 13, 4), S(13, 4, 13, 8),
    S(13, 8, 9, 8), S(9, 8, 9, 4),
    S(4, 12, 14, 12), S(18, 12, 20, 12), S(14, 10, 18, 10), S(18, 10, 18, 14),
    S(18, 14, 14, 14), S(14, 14, 14, 10),
    S(4, 18, 6, 18), S(10, 18, 20, 18), S(6, 16, 10, 16), S(10, 16, 10, 20),
    S(10, 20, 6, 20), S(6, 20, 6, 16),
};
static const stroke_t hardware[] = {
    S(6, 6, 18, 6), S(18, 6, 18, 18), S(18, 18, 6, 18), S(6, 18, 6, 6),
    S(9, 9, 15, 9), S(15, 9, 15, 15), S(15, 15, 9, 15), S(9, 15, 9, 9),
    S(9, 3, 9, 6), S(15, 3, 15, 6), S(9, 18, 9, 21), S(15, 18, 15, 21),
    S(3, 9, 6, 9), S(3, 15, 6, 15), S(18, 9, 21, 9), S(18, 15, 21, 15),
};
static const stroke_t log_viewer[] = {
    S(5, 3, 17, 3), S(17, 3, 19, 5), S(19, 5, 19, 18),
    S(19, 18, 16, 21), S(16, 21, 5, 21), S(5, 21, 5, 3),
    S(8, 8, 8, 8), S(11, 8, 16, 8), S(8, 12, 8, 12), S(11, 12, 16, 12),
    S(8, 16, 8, 16), S(11, 16, 15, 16),
};
#undef PAGE
#undef S

#define CATALOG(X) \
    X(terminal, terminal) X(about, about) X(textedit, text) X(textfile, text) \
    X(richtext, rich) X(folder, folder) X(generic_file, file) X(package, package) \
    X(versions, versions) X(floppy, floppy) X(system, system) X(setup, setup) \
    X(disk, disk) X(cd, cd) X(paint, brush) X(photos, photos) X(usb, usb) \
    X(task, task) X(settings, settings) X(hardware, hardware) X(log, log_viewer) X(missing, file)

#define DEFINE_ICON(name, path) const icon_t icon_##name = {0};
CATALOG(DEFINE_ICON)
#undef DEFINE_ICON

typedef struct {
  const icon_t *icon;
  const stroke_t *strokes;
  unsigned count;
  uint8_t *masks[3];
} glyph_t;

static glyph_t catalog[] = {
#define GLYPH(name, path) {&icon_##name, path, sizeof(path) / sizeof(*path), {0}},
    CATALOG(GLYPH)
#undef GLYPH
};
#undef CATALOG

static const int sizes[] = {16, 20, 24};
extern void aa_blend_pixel(gfx_context_t *ctx, int x, int y, uint32_t color, uint8_t alpha);

static inline int min(int a, int b) { return a < b ? a : b; }
static inline int max(int a, int b) { return a > b ? a : b; }

static bool in_stroke(int x, int y, int ax, int ay, int bx, int by, int radius) {
  int sx = bx - ax, sy = by - ay;
  int dx = x - ax, dy = y - ay;
  int length = sx * sx + sy * sy;
  int projection = dx * sx + dy * sy;
  int squared = radius * radius;
  if (projection <= 0) return dx * dx + dy * dy <= squared;
  if (projection >= length) {
    dx = x - bx;
    dy = y - by;
    return dx * dx + dy * dy <= squared;
  }
  int cross = dx * sy - dy * sx;
  return (int64_t)cross * cross <= squared * length;
}

static void rasterize(uint8_t *mask, int px, const glyph_t *glyph) {
  int radius = 3 * ui_scale; /* quarter-pixel units */
  for (unsigned i = 0; i < glyph->count; ++i) {
    const stroke_t *s = &glyph->strokes[i];
    int ax = (s->x1 * px + 3) / 6, ay = (s->y1 * px + 3) / 6;
    int bx = (s->x2 * px + 3) / 6, by = (s->y2 * px + 3) / 6;
    int l = max(0, (min(ax, bx) - radius) / 4);
    int r = min(px - 1, (max(ax, bx) + radius) / 4);
    int t = max(0, (min(ay, by) - radius) / 4);
    int b = min(px - 1, (max(ay, by) + radius) / 4);
    for (int y = t; y <= b; ++y) {
      for (int x = l; x <= r; ++x) {
        for (int sample = 0; sample < 4; ++sample) {
          int sx = x * 4 + 1 + (sample & 1) * 2;
          int sy = y * 4 + 1 + (sample >> 1) * 2;
          if (in_stroke(sx, sy, ax, ay, bx, by, radius)) mask[y * px + x] |= 1U << sample;
        }
      }
    }
  }
  static const uint8_t alpha[] = {0, 64, 64, 128, 64, 128, 128, 192,
                                  64, 128, 128, 192, 128, 192, 192, 255};
  for (int i = 0; i < px * px; ++i) mask[i] = alpha[mask[i]];
}

void icons_init(void) {
  size_t per_glyph = 0;
  for (unsigned i = 0; i < 3; ++i) per_glyph += sizes[i] * sizes[i] * ui_scale * ui_scale;
  size_t bytes = sizeof(catalog) / sizeof(*catalog) * per_glyph;
  uint8_t *next = kalloc(bytes);
  if (!next) return;
  memset(next, 0, bytes);
  for (unsigned n = 0; n < sizeof(catalog) / sizeof(*catalog); ++n) {
    for (unsigned i = 0; i < 3; ++i) {
      int px = sizes[i] * ui_scale;
      catalog[n].masks[i] = next;
      rasterize(next, px, &catalog[n]);
      next += px * px;
    }
  }
}

void icon_draw_ui(gfx_context_t *ctx, int x, int y, const icon_t *icon,
                  uint32_t ink, int size) {
  unsigned n = 0;
  while (n + 1 < sizeof(catalog) / sizeof(*catalog) && catalog[n].icon != icon) ++n;
  const glyph_t *glyph = &catalog[n];
  unsigned index = size == 24 ? 2 : size == 20 ? 1 : 0;
  size = sizes[index];
  int px = size * ui_scale;
  rect_t r = {x * ui_scale, y * ui_scale, px, px}, clip;
  if (!rect_intersect(&r, &ctx->clip_rect, &clip)) return;
  const uint8_t *mask = glyph->masks[index];
  if (!mask) {
    for (unsigned i = 0; i < glyph->count; ++i) {
      const stroke_t *s = &glyph->strokes[i];
      gfx_draw_line(ctx, x + s->x1 * size / 24, y + s->y1 * size / 24,
                    x + s->x2 * size / 24, y + s->y2 * size / 24, ink);
    }
    return;
  }
  for (int py = clip.y; py < clip.y + clip.h; ++py) {
    const uint8_t *row = mask + (py - r.y) * px;
    for (int x0 = clip.x; x0 < clip.x + clip.w; ++x0) {
      uint8_t alpha = row[x0 - r.x];
      if (alpha) aa_blend_pixel(ctx, x0, py, ink, alpha);
    }
  }
}

void icon_draw_outline(gfx_context_t *ctx, int x, int y, const icon_t *icon, uint32_t ink) {
  icon_draw_ui(ctx, x, y, icon, ink, 16);
}
