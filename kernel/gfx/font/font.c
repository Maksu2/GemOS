#include "font.h"
#include "../../ui/palette.h"
#include "../../ui/ui_scale.h"
#include "../../ui/words.h"
#include "../primitives.h"
#include <gemos/utf8.h>
#include <string.h>

/* assets/ui.gfb: a count, then these records, then what they point to.
 * docs/design/bake_ui.py writes it. */
typedef struct {
  uint8_t size, strong, mono, scale;
  int16_t cap; /* height of a capital, pixels */
  uint16_t phases, glyphs, pairs;
  uint32_t codes, advance, cells, pair, kern, data;
} font_t;

typedef struct {
  uint32_t at;
  int8_t left, top;
  uint8_t width, height;
} cell_t;

static const uint8_t *file;
static const font_t *fonts;
static unsigned font_count;

void font_init(const uint8_t *data) {
  file = data;
  font_count = *(const uint32_t *)(const void *)(data + 4);
  fonts = (const font_t *)(const void *)(data + 8);
}

static const font_t *pick(int size, int scale, bool mono) {
  bool strong = (size & FONT_BOLD) != 0;
  const font_t *best = fonts;
  int lowest = 1 << 20;
  size &= FONT_BOLD - 1;
  for (unsigned i = 0; i < font_count; ++i) {
    const font_t *f = &fonts[i];
    if (f->scale != scale || (f->mono != 0) != mono) continue;
    int miss = f->size > size ? f->size - size : size - f->size;
    /* the sizes of titles exist only as strong cuts */
    if (!mono && size < 15 && (f->strong != 0) != strong) miss += 100;
    if (!mono && f->size == 15 && size != 15) miss += 50;
    if (miss < lowest) { lowest = miss; best = f; }
  }
  return best;
}

static int find16(const uint16_t *list, int count, unsigned value) {
  int low = 0, high = count;
  while (low < high) {
    int middle = (low + high) / 2;
    if (list[middle] < value) low = middle + 1;
    else high = middle;
  }
  return low < count && list[low] == value ? low : -1;
}

typedef struct {
  const font_t *font, *spare; /* spare has every letter the files may hold */
  int at;                     /* 1/64 px from the start of the line */
  int last;
} pen_t;

static pen_t pen(int size, int scale) {
  const font_t *f = pick(size, scale, false);
  return (pen_t){f, pick(14, scale, false), 0, -1};
}

/* The next letter: which font has it and its number there; moves the pen
 * over the kerning. */
static int letter(pen_t *p, uint32_t code, const font_t **from) {
  const font_t *f = p->font;
  int n = find16((const uint16_t *)(const void *)(file + f->codes), f->glyphs, code);
  if (n < 0) {
    f = p->spare;
    n = find16((const uint16_t *)(const void *)(file + f->codes), f->glyphs, code);
    if (n < 0) {
      f = p->font;
      n = find16((const uint16_t *)(const void *)(file + f->codes), f->glyphs, '?');
    }
  }
  if (f == p->font && p->last >= 0) {
    const uint32_t *list = (const uint32_t *)(const void *)(file + f->pair);
    uint32_t want = (uint32_t)p->last << 16 | (uint32_t)n;
    int low = 0, high = f->pairs;
    while (low < high) {
      int middle = (low + high) / 2;
      if (list[middle] < want) low = middle + 1;
      else high = middle;
    }
    if (low < f->pairs && list[low] == want)
      p->at += ((const int8_t *)(file + f->kern))[low];
  }
  p->last = f == p->font ? n : -1;
  *from = f;
  return n;
}

static int advance(const font_t *f, int n) {
  return ((const uint16_t *)(const void *)(file + f->advance))[n];
}

/* x, y: the pen on the baseline, pixels */
static void blit(gfx_context_t *ctx, const font_t *f, int cell, int x, int y, uint32_t color) {
  const cell_t *c = (const cell_t *)(const void *)(file + f->cells) + cell;
  const uint8_t *data = file + f->data + c->at;
  const rect_t *clip = &ctx->clip_rect;
  int pitch = (c->width + 1) / 2;
  x += c->left;
  y -= c->top;
  int from = clip->x > x ? clip->x - x : 0;
  int to = clip->x + clip->w < x + c->width ? clip->x + clip->w - x : c->width;
  int row = clip->y > y ? clip->y - y : 0;
  int end = clip->y + clip->h < y + c->height ? clip->y + clip->h - y : c->height;
  for (; row < end; ++row) {
    const uint8_t *line = data + row * pitch;
    uint32_t *out = ctx->framebuffer + (y + row) * (int)(ctx->pitch / 4U) + x;
    for (int i = from; i < to; ++i) {
      uint32_t a = i & 1 ? line[i >> 1] & 15U : (uint32_t)line[i >> 1] >> 4;
      if (a == 15U) out[i] = color;
      else if (a) out[i] = gfx_blend(out[i], color, a * 17U);
    }
  }
}

/* Draws up to the end of the line; x and y in pixels, y the baseline.
 * Returns the width in pixels. */
static int line(gfx_context_t *ctx, int size, int scale, int x, int y, const char *text,
                const char *end, uint32_t color) {
  pen_t p = pen(size, scale);
  bool seen = !ctx || (y - 2 * (size & 255) * scale < ctx->clip_rect.y + ctx->clip_rect.h &&
                       y + (size & 255) * scale > ctx->clip_rect.y);
  while (*text && *text != '\n' && text != end) {
    const font_t *f;
    int n = letter(&p, gemos_utf8_znext(&text), &f);
    if (ctx && seen) {
      int place = (p.at * f->phases + 32) >> 6;
      blit(ctx, f, n * f->phases + place % f->phases, x + place / f->phases, y, color);
    }
    p.at += advance(f, n);
  }
  return (p.at + 32) >> 6;
}

static int ascent(int size, int scale) { return ((size & 255) * scale * 31 + 16) / 32; }

bool font_line_visible(const gfx_context_t *ctx, int y, int size) {
  int top = y * ui_scale, height = (size & 255) * ui_scale * 3 / 2;
  return ctx->clip_rect.h > 0 && top < ctx->clip_rect.y + ctx->clip_rect.h &&
         top + height > ctx->clip_rect.y;
}

static void text_at(gfx_context_t *ctx, int x, int y, const char *text, int size,
                    uint32_t color, int scale) {
  if (!file || !text) return;
  text = ui_words(text);
  color = ui_color(color);
  for (;;) {
    line(ctx, size, scale, x * scale, y * scale + ascent(size, scale), text, NULL, color);
    text = strchr(text, '\n');
    if (!text) return;
    ++text;
    y += (size & 255) * 5 / 4;
  }
}

void font_draw_text(gfx_context_t *ctx, int x, int y, const char *text, int size,
                    uint32_t color) {
  text_at(ctx, x, y, text, size, color, ui_scale);
}

void font_draw_pixels(gfx_context_t *ctx, int x, int y, const char *text, int size,
                      uint32_t color) {
  text_at(ctx, x, y, text, size, color, 1);
}

int font_text_width(const char *text, int size) {
  if (!file || !text) return 0;
  text = ui_words(text);
  return (line(NULL, size, ui_scale, 0, 0, text, NULL, 0) + ui_scale - 1) / ui_scale;
}

int font_text_fit(const char *text, int bytes, int size, int width, int *used) {
  pen_t p = pen(size, ui_scale);
  const char *next = text, *end = text + bytes;
  int room = width * ui_scale * 64, fit = 0, at = 0;
  while (next < end && *next && *next != '\n') {
    const font_t *f;
    int n = letter(&p, gemos_utf8_znext(&next), &f);
    p.at += advance(f, n);
    if (p.at > room || next > end) break;
    fit = (int)(next - text);
    at = p.at;
  }
  *used = (at / 64 + ui_scale - 1) / ui_scale;
  return fit;
}

/* The line from x (pixels), no wider than room: shortened where needed */
static int fitted(gfx_context_t *ctx, int x, int baseline, const char *text, int size,
                  int scale, uint32_t color, int room, int align) {
  static const char dots[] = "…";
  int width = line(NULL, size, scale, 0, 0, text, NULL, 0);
  if (width <= room)
    return x + (room - width) * align / 2 +
           line(ctx, size, scale, x + (room - width) * align / 2, baseline, text, NULL, color);
  room -= line(NULL, size, scale, 0, 0, dots, NULL, 0);
  if (room < 0) return x;
  pen_t p = pen(size, scale);
  const char *end = text, *next = text;
  while (*next && *next != '\n') {
    const font_t *f;
    int n = letter(&p, gemos_utf8_znext(&next), &f);
    p.at += advance(f, n);
    if ((p.at >> 6) > room) break;
    end = next;
  }
  while (end > text && (end[-1] == ' ' || end[-1] == '.' || end[-1] == ',')) --end;
  x += line(ctx, size, scale, x, baseline, text, end, color);
  return x + line(ctx, size, scale, x, baseline, dots, NULL, color);
}

void font_draw_text_fit(gfx_context_t *ctx, int x, int y, const char *text, int size,
                        uint32_t color, int width) {
  if (!file || !text || width <= 0) return;
  text = ui_words(text);
  fitted(ctx, x * ui_scale, y * ui_scale + ascent(size, ui_scale), text, size, ui_scale,
         ui_color(color), width * ui_scale, 0);
}

static int label(gfx_context_t *ctx, rect_t box, const char *text, int size, uint32_t color,
                 int align, int scale) {
  if (!file || !text || box.w <= 0) return box.x;
  text = ui_words(text);
  int cap = pick(size, scale, false)->cap;
  int baseline = box.y * scale + (box.h * scale + cap + 1) / 2;
  return fitted(ctx, box.x * scale, baseline, text, size, scale, ui_color(color),
                box.w * scale, align) / scale;
}

int font_label(gfx_context_t *ctx, rect_t box, const char *text, int size, uint32_t color,
               int align) {
  return label(ctx, box, text, size, color, align, ui_scale);
}

int font_label_pixels(gfx_context_t *ctx, rect_t box, const char *text, int size,
                      uint32_t color, int align) {
  return label(ctx, box, text, size, color, align, 1);
}

void font_draw_cell(gfx_context_t *ctx, int x, int y, int cell_w, uint32_t c, int size,
                    uint32_t color) {
  if (!file) return;
  const font_t *f = pick(size, ui_scale, true);
  int n = find16((const uint16_t *)(const void *)(file + f->codes), f->glyphs, c);
  if (n < 0) n = find16((const uint16_t *)(const void *)(file + f->codes), f->glyphs, '?');
  if (n < 0) return;
  /* every letter of the typeface is as wide: the cell only adds air */
  int left = x * ui_scale + (cell_w * ui_scale * 64 - advance(f, n) + 64) / 128;
  blit(ctx, f, n * f->phases, left, y * ui_scale + ascent(size, ui_scale), ui_color(color));
}
