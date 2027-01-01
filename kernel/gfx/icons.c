#include "icons.h"
#include "signs_data.h"
#include "../include/heap.h"
#include "../ui/palette.h"
#include "../ui/ui_scale.h"
#include <string.h>

const icon_t icon_terminal = {GEMOS_SIGN_TERMINAL}, icon_about = {GEMOS_SIGN_GEM};
const icon_t icon_textedit = {GEMOS_SIGN_EDITOR}, icon_missing = {GEMOS_SIGN_SETTINGS};
const icon_t icon_versions = {GEMOS_SIGN_VERSIONS}, icon_package = {GEMOS_SIGN_PACK};
const icon_t icon_floppy = {GEMOS_SIGN_DRIVE}, icon_system = {GEMOS_SIGN_GEM};
const icon_t icon_setup = {GEMOS_SIGN_DRIVE}, icon_disk = {GEMOS_SIGN_DRIVE}, icon_cd = {GEMOS_SIGN_CD};
const icon_t icon_paint = {GEMOS_SIGN_PAINT}, icon_photos = {GEMOS_SIGN_PHOTOS};
const icon_t icon_richtext = {GEMOS_SIGN_RICH}, icon_task = {GEMOS_SIGN_TASKS};
const icon_t icon_settings = {GEMOS_SIGN_SETTINGS}, icon_hardware = {GEMOS_SIGN_SYSTEM};
const icon_t icon_log = {GEMOS_SIGN_LOG}, icon_usb = {GEMOS_SIGN_USB};
const icon_t icon_folder = {GEMOS_SIGN_FOLDER}, icon_files = {GEMOS_SIGN_FILES};
const icon_t icon_textfile = {GEMOS_SIGN_TEXT}, icon_generic_file = {GEMOS_SIGN_TEXT};

/* A sign at one size is computed when first drawn and kept: for every
 * pixel how much of it is covered and how far down its shape it lies. */
typedef struct { uint8_t alpha, tone; } spot_t;
typedef struct { uint16_t sign, px; spot_t *spots; } kept_t;

#define KEPT 128
#define GRID 64     /* units of an outline; a unit is 64 steps in the table */
#define LINES_PX 12 /* lines a pixel; sideways the cover is exact */
#define POINTS_MAX 1400
#define CROSSINGS 64

static kept_t kept[KEPT];
static unsigned kept_next;

static int size_of(int v) { return v < 0 ? -v : v; }

/* Straight edges go to whole pixels, what lies between them follows.
 * Values are 1/64 of a unit before and 1/64 of a pixel after. */
typedef struct { int key[40], to[40], count; } axis_t;

static int scaled(int v, int px) { return v * px / GRID; }

static void axis_edges(axis_t *axis, unsigned first, unsigned last, int m, int px) {
  axis->count = 0;
  for (unsigned c = first; c < last; ++c) {
    unsigned from = c ? sign_contours[c - 1] : 0, to = sign_contours[c];
    for (unsigned i = from; i < to; ++i) {
      const int16_t *p = sign_points[i], *q = sign_points[i + 1 < to ? i + 1 : from];
      if (size_of(p[m] - q[m]) > 1 || size_of(p[1 - m] - q[1 - m]) < 224) continue;
      int at = 0;
      while (at < axis->count && axis->key[at] < p[m] - 1) ++at;
      if (at < axis->count && axis->key[at] <= p[m] + 1) continue;
      if (axis->count == 40) continue;
      for (int k = axis->count++; k > at; --k) axis->key[k] = axis->key[k - 1];
      axis->key[at] = p[m];
    }
  }
  for (int i = 0; i < axis->count; ++i) {
    int to = (scaled(axis->key[i], px) + 32) >> 6 << 6;
    if (i && to <= axis->to[i - 1] && scaled(axis->key[i] - axis->key[i - 1], px) > 35)
      to = axis->to[i - 1] + 64;
    axis->to[i] = to;
  }
}

static int snapped(const axis_t *axis, int v, int px) {
  int n = axis->count, i = 0;
  if (!n) return scaled(v, px);
  while (i < n && axis->key[i] < v - 1) ++i;
  if (i == n) return scaled(v - axis->key[n - 1], px) + axis->to[n - 1];
  if (size_of(axis->key[i] - v) <= 1) return axis->to[i];
  if (!i) return scaled(v - axis->key[0], px) + axis->to[0];
  return axis->to[i - 1] + (axis->to[i] - axis->to[i - 1]) * (v - axis->key[i - 1]) /
                               (axis->key[i] - axis->key[i - 1]);
}

static void draw_layer(spot_t *out, int px, const int (*points)[2], unsigned base,
                       unsigned first, unsigned last) {
  static int cover[400];
  int top = 1 << 20, bottom = -(1 << 20);
  for (unsigned i = first ? sign_contours[first - 1] : 0; i < sign_contours[last - 1]; ++i) {
    int y = points[i - base][1];
    if (y < top) top = y;
    if (y > bottom) bottom = y;
  }
  for (int row = 0; row < px; ++row) {
    if (row * 64 + 64 <= top || row * 64 >= bottom) continue;
    memset(cover, 0, (size_t)px * sizeof(cover[0]));
    for (int q = 0; q < LINES_PX; ++q) {
      int y = row * 64 + (q * 64 + 32) / LINES_PX, x[CROSSINGS], n = 0;
      for (unsigned c = first; c < last; ++c) {
        unsigned from = c ? sign_contours[c - 1] : 0, to = sign_contours[c];
        for (unsigned i = from; i < to; ++i) {
          const int *a = points[i - base], *b = points[(i + 1 < to ? i + 1 : from) - base];
          if ((a[1] <= y) == (b[1] <= y) || n == CROSSINGS) continue;
          int at = a[0] + (y - a[1]) * (b[0] - a[0]) / (b[1] - a[1]), k = n++;
          for (; k && x[k - 1] > at; --k) x[k] = x[k - 1];
          x[k] = at;
        }
      }
      for (int i = 0; i + 1 < n; i += 2) {
        int l = x[i] < 0 ? 0 : x[i], r = x[i + 1] > px * 64 ? px * 64 : x[i + 1];
        for (int k = l >> 6; k < px && k * 64 < r; ++k) {
          int from = l > k * 64 ? l : k * 64, to = r < k * 64 + 64 ? r : k * 64 + 64;
          if (to > from) cover[k] += to - from;
        }
      }
    }
    int tone = bottom > top ? (row * 64 + 32 - top) * 255 / (bottom - top) : 0;
    for (int i = 0; i < px; ++i) {
      int a = cover[i] * 255 / (64 * LINES_PX);
      spot_t *spot = &out[row * px + i];
      if (a > spot->alpha)
        *spot = (spot_t){(uint8_t)(a > 255 ? 255 : a), (uint8_t)(tone < 0 ? 0 : tone > 255 ? 255 : tone)};
    }
  }
}

static const spot_t *spots_of(unsigned sign, int px) {
  static int points[POINTS_MAX][2];
  for (unsigned i = 0; i < KEPT; ++i)
    if (kept[i].spots && kept[i].sign == sign && kept[i].px == px) return kept[i].spots;
  if (px < 1 || px > 400) return NULL;
  spot_t *spots = kalloc((size_t)px * px * sizeof(*spots));
  if (!spots) return NULL;
  memset(spots, 0, (size_t)px * px * sizeof(*spots));
  unsigned layer = sign ? sign_table[sign - 1].end : 0, end = sign_table[sign].end;
  unsigned first = layer ? sign_layers[layer - 1] : 0, last = sign_layers[end - 1];
  unsigned base = first ? sign_contours[first - 1] : 0, count = sign_contours[last - 1] - base;
  axis_t across = {.count = 0}, down = {.count = 0};
  if (count > POINTS_MAX) { kfree(spots); return NULL; }
  if (sign_table[sign].snap) {
    axis_edges(&across, first, last, 0, px);
    axis_edges(&down, first, last, 1, px);
  }
  for (unsigned i = 0; i < count; ++i) {
    points[i][0] = snapped(&across, sign_points[base + i][0], px);
    points[i][1] = snapped(&down, sign_points[base + i][1], px);
  }
  for (; layer < end; ++layer)
    draw_layer(spots, px, points, base, layer ? sign_layers[layer - 1] : 0, sign_layers[layer]);
  kept_t *slot = &kept[kept_next++ % KEPT];
  if (slot->spots) kfree(slot->spots);
  *slot = (kept_t){(uint16_t)sign, (uint16_t)px, spots};
  return spots;
}

static void draw(gfx_context_t *ctx, int x, int y, int px, unsigned sign, uint32_t light,
                 uint32_t dark) {
  rect_t box = {x, y, px, px}, clip;
  if (sign >= GEMOS_SIGN_COUNT || !rect_intersect(&box, &ctx->clip_rect, &clip)) return;
  const spot_t *spots = spots_of(sign, px);
  if (!spots) return;
  for (int j = clip.y; j < clip.y + clip.h; ++j) {
    const spot_t *row = spots + (j - y) * px - x;
    uint32_t *out = ctx->framebuffer + j * (int)(ctx->pitch / 4U);
    for (int i = clip.x; i < clip.x + clip.w; ++i) {
      if (!row[i].alpha) continue;
      uint32_t ink = light == dark ? light : gfx_blend(light, dark, row[i].tone);
      out[i] = gfx_blend(out[i], ink, row[i].alpha);
    }
  }
}

static void draw_color(gfx_context_t *ctx, int x, int y, int px, unsigned sign) {
  uint32_t light = sign_table[sign].light, dark = sign_table[sign].dark;
  if (!dark) light = dark = ui_color(UI_ACCENT);
  else if (sign == GEMOS_SIGN_TERMINAL && ui_dark()) { light = 0xd3dae1; dark = 0xa9b3be; }
  draw(ctx, x, y, px, sign, light == dark ? light : ui_mix(light, dark, 550), dark);
}

void sign_draw(gfx_context_t *ctx, int x, int y, int size, unsigned sign, uint32_t ink) {
  ink = ui_color(ink);
  draw(ctx, x * ui_scale, y * ui_scale, size * ui_scale, sign, ink, ink);
}

void sign_draw_color(gfx_context_t *ctx, int x, int y, int size, unsigned sign) {
  if (sign < GEMOS_SIGN_COUNT) draw_color(ctx, x * ui_scale, y * ui_scale, size * ui_scale, sign);
}

void sign_draw_pixels(gfx_context_t *ctx, int x, int y, int size, unsigned sign, uint32_t ink,
                      bool color) {
  if (sign >= GEMOS_SIGN_COUNT) return;
  if (color) draw_color(ctx, x, y, size, sign);
  else draw(ctx, x, y, size, sign, ui_color(ink), ui_color(ink));
}
