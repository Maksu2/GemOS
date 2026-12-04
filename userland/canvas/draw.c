#include <gemos/canvas.h>
#include "../common/malloc.h"
#include <string.h>
#include <stdbool.h>

static int32_t min(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t max(int32_t a, int32_t b) { return a > b ? a : b; }
static int32_t abs_diff(int32_t a, int32_t b) { return max(a, b) - min(a, b); }

static bool valid(const gemos_surface_t *s) {
  return s && s->pixels && s->width > 0 && s->height > 0 &&
         (uint32_t)s->width <= GEMOS_CANVAS_MAX_WIDTH &&
         (uint32_t)s->height <= GEMOS_CANVAS_MAX_HEIGHT &&
         s->stride >= s->width && (uint32_t)s->stride <= GEMOS_CANVAS_MAX_WIDTH;
}

/* Clip in wide arithmetic so even INT_MIN/INT_MAX rectangles are safe. */
static gemos_canvas_rect_t clip(const gemos_surface_t *s, gemos_canvas_rect_t r) {
  int64_t right = (int64_t)r.x + r.w;
  int64_t bottom = (int64_t)r.y + r.h;
  int32_t x = max(r.x, 0), y = max(r.y, 0);
  if (r.w <= 0 || r.h <= 0 || right <= x || bottom <= y ||
      x >= s->width || y >= s->height) return (gemos_canvas_rect_t){0};
  return (gemos_canvas_rect_t){x, y,
      (right < s->width ? (int32_t)right : s->width) - x,
      (bottom < s->height ? (int32_t)bottom : s->height) - y};
}

int32_t gemos_canvas_present(int32_t handle, const gemos_surface_t *s,
                             gemos_canvas_rect_t rect) {
  if (!valid(s)) return GEMOS_ERR_INVAL;
  rect = clip(s, rect);
  if (!rect.w || !rect.h) return GEMOS_OK;
  gemos_canvas_update_t update = {
      s->pixels + rect.y * s->stride + rect.x, (uint32_t)s->stride, rect};
  return gemos_canvas_submit(handle, &update);
}

int32_t gemos_draw_text(const gemos_surface_t *s, gemos_point_t at,
                        const char *text, uint32_t size, uint32_t color) {
  if (!valid(s)) return GEMOS_ERR_INVAL;
  gemos_canvas_text_t request = {s->pixels, (uint32_t)s->width, (uint32_t)s->height,
      (uint32_t)s->stride, at.x, at.y, size, color & 0xffffffU, text};
  return gemos_syscall1(SYS_canvas_text, (uintptr_t)&request);
}

static void fill(const gemos_surface_t *s, gemos_canvas_rect_t rect, uint32_t color) {
  rect = clip(s, rect);
  if (!rect.w || !rect.h) return;
  for (int32_t y = rect.y; y < rect.y + rect.h; ++y) {
    uint32_t *row = s->pixels + y * s->stride + rect.x;
    for (int32_t x = 0; x < rect.w; ++x) row[x] = color;
  }
}

void gemos_draw_fill(const gemos_surface_t *s, gemos_canvas_rect_t rect, uint32_t color) {
  if (valid(s)) fill(s, rect, color & 0xffffffU);
}

void gemos_draw_round(const gemos_surface_t *s, gemos_canvas_rect_t rect,
                       int32_t radius, uint32_t color) {
  if (!valid(s) || rect.w <= 0 || rect.h <= 0 || radius < 0 || radius > 19) return;
  if (radius > rect.w / 2) radius = rect.w / 2;
  if (radius > rect.h / 2) radius = rect.h / 2;
  color &= 0xffffffU;
  for (int32_t y = 0, inset = radius; y < radius; ++y) {
    int32_t dy = 2 * (radius - y) - 1;
    while (inset > 0) {
      int32_t dx = 2 * (radius - inset + 1) - 1;
      if (dx * dx + dy * dy > 4 * radius * radius) break;
      --inset;
    }
    int32_t width = rect.w - 2 * inset;
    fill(s, (gemos_canvas_rect_t){rect.x + inset, rect.y + y, width, 1}, color);
    fill(s, (gemos_canvas_rect_t){rect.x + inset, rect.y + rect.h - 1 - y, width, 1}, color);
  }
  fill(s, (gemos_canvas_rect_t){rect.x, rect.y + radius, rect.w, rect.h - 2 * radius}, color);
}

static bool point_in_range(gemos_point_t p) {
  return p.x >= -4096 && p.x <= 4096 && p.y >= -4096 && p.y <= 4096;
}

static void stamp(const gemos_surface_t *s, int32_t x, int32_t y,
                  int32_t thickness, uint32_t color) {
  fill(s, (gemos_canvas_rect_t){x - (thickness - 1) / 2, y - (thickness - 1) / 2,
                              thickness, thickness}, color);
}

void gemos_draw_line(const gemos_surface_t *s, gemos_point_t a, gemos_point_t b,
                     int32_t thickness, uint32_t color) {
  if (!valid(s) || !point_in_range(a) || !point_in_range(b) ||
      thickness < 1 || thickness > 32) return;
  int32_t dx = abs_diff(a.x, b.x), dy = -abs_diff(a.y, b.y);
  int32_t sx = a.x < b.x ? 1 : -1, sy = a.y < b.y ? 1 : -1;
  int32_t error = dx + dy;
  color &= 0xffffffU;
  for (;;) {
    stamp(s, a.x, a.y, thickness, color);
    if (a.x == b.x && a.y == b.y) break;
    int32_t twice = 2 * error;
    if (twice >= dy) { error += dy; a.x += sx; }
    if (twice <= dx) { error += dx; a.y += sy; }
  }
}

void gemos_draw_rect(const gemos_surface_t *s, gemos_canvas_rect_t r,
                     int32_t thickness, uint32_t color) {
  if (!valid(s) || r.w <= 0 || r.h <= 0 || thickness < 1 || thickness > 32) return;
  color &= 0xffffffU;
  int64_t right = (int64_t)r.x + r.w - min(thickness, r.w);
  int64_t bottom = (int64_t)r.y + r.h - min(thickness, r.h);
  fill(s, (gemos_canvas_rect_t){r.x, r.y, r.w, min(thickness, r.h)}, color);
  fill(s, (gemos_canvas_rect_t){r.x, r.y, min(thickness, r.w), r.h}, color);
  if (bottom < s->height)
    fill(s, (gemos_canvas_rect_t){r.x, (int32_t)bottom, r.w, min(thickness, r.h)}, color);
  if (right < s->width)
    fill(s, (gemos_canvas_rect_t){(int32_t)right, r.y, min(thickness, r.w), r.h}, color);
}

/* Trace the discrete ellipse with half-pixel precision at even dimensions.
 * Incremental error terms are kept wide for large clipped shapes. */
void gemos_draw_ellipse(const gemos_surface_t *s, gemos_point_t a, gemos_point_t b,
                        int32_t thickness, uint32_t color) {
  if (!valid(s) || !point_in_range(a) || !point_in_range(b) ||
      thickness < 1 || thickness > 32) return;
  int32_t left = min(a.x, b.x), right = max(a.x, b.x);
  int32_t top = min(a.y, b.y), bottom = max(a.y, b.y);
  int64_t w = right - left, h = bottom - top;
  if (!w || !h) { gemos_draw_line(s, a, b, thickness, color); return; }

  int64_t odd = h & 1;
  int64_t dx = 4 * (1 - w) * h * h;
  int64_t dy = 4 * (odd + 1) * w * w;
  int64_t error = dx + dy + odd * w * w;
  top += (int32_t)((h + 1) / 2);
  bottom = top - (int32_t)odd;
  int64_t step_y = 8 * w * w, step_x = 8 * h * h;
  color &= 0xffffffU;
  do {
    stamp(s, right, top, thickness, color);
    stamp(s, left, top, thickness, color);
    stamp(s, left, bottom, thickness, color);
    stamp(s, right, bottom, thickness, color);
    int64_t twice = 2 * error;
    if (twice <= dy) {
      ++top;
      --bottom;
      dy += step_y;
      error += dy;
    }
    if (twice >= dx || 2 * error > dy) {
      ++left;
      --right;
      dx += step_x;
      error += dx;
    }
  } while (left <= right);
  while (top - bottom < h) {
    stamp(s, left - 1, top, thickness, color);
    stamp(s, right + 1, top++, thickness, color);
    stamp(s, left - 1, bottom, thickness, color);
    stamp(s, right + 1, bottom--, thickness, color);
  }
}

typedef struct { uint16_t x, y; } flood_point_t;

static void enqueue(const gemos_surface_t *s, flood_point_t *queue, size_t *count,
                    int32_t x, int32_t y, uint32_t previous, uint32_t color) {
  uint32_t *pixel = s->pixels + y * s->stride + x;
  if (*pixel == previous) {
    *pixel = color;
    queue[(*count)++] = (flood_point_t){(uint16_t)x, (uint16_t)y};
  }
}

int32_t gemos_draw_flood(const gemos_surface_t *s, gemos_point_t seed, uint32_t color,
                        gemos_canvas_rect_t *changed) {
  if (!valid(s) || !changed || seed.x < 0 || seed.y < 0 ||
      seed.x >= s->width || seed.y >= s->height) return GEMOS_ERR_INVAL;
  *changed = (gemos_canvas_rect_t){0};
  color &= 0xffffffU;
  uint32_t previous = s->pixels[seed.y * s->stride + seed.x];
  if (previous == color) return GEMOS_OK;

  flood_point_t *queue = malloc((size_t)s->width * s->height * sizeof(*queue));
  if (!queue) return GEMOS_ERR_NOMEM;
  int32_t x0 = seed.x, x1 = seed.x, y0 = seed.y, y1 = seed.y;
  size_t count = 0;
  enqueue(s, queue, &count, seed.x, seed.y, previous, color);
  for (size_t read = 0; read < count; ++read) {
    int32_t x = queue[read].x, y = queue[read].y;
    x0 = min(x0, x); x1 = max(x1, x);
    y0 = min(y0, y); y1 = max(y1, y);
    if (x > 0) enqueue(s, queue, &count, x - 1, y, previous, color);
    if (x + 1 < s->width) enqueue(s, queue, &count, x + 1, y, previous, color);
    if (y > 0) enqueue(s, queue, &count, x, y - 1, previous, color);
    if (y + 1 < s->height) enqueue(s, queue, &count, x, y + 1, previous, color);
  }
  free(queue);
  *changed = (gemos_canvas_rect_t){x0, y0, x1 - x0 + 1, y1 - y0 + 1};
  return GEMOS_OK;
}

void gemos_draw_blit(const gemos_surface_t *dst, gemos_point_t at,
                     const gemos_surface_t *src, gemos_canvas_rect_t rect) {
  if (!valid(dst) || !valid(src)) return;
  gemos_canvas_rect_t source = clip(src, rect);
  if (!source.w || !source.h) return;
  int64_t x = (int64_t)at.x + source.x - rect.x;
  int64_t y = (int64_t)at.y + source.y - rect.y;
  if (x >= dst->width || x + source.w <= 0 || y >= dst->height || y + source.h <= 0)
    return;
  gemos_canvas_rect_t target = clip(dst, (gemos_canvas_rect_t){
      (int32_t)x, (int32_t)y, source.w, source.h});
  source.x += (int32_t)(target.x - x);
  source.y += (int32_t)(target.y - y);
  const uint32_t *from = src->pixels + source.y * src->stride + source.x;
  uint32_t *to = dst->pixels + target.y * dst->stride + target.x;
  uintptr_t src_addr = (uintptr_t)from, dst_addr = (uintptr_t)to;
  size_t bytes = (size_t)target.w * 4U;
  size_t src_span = (size_t)(target.h - 1) * src->stride * 4U + bytes;
  size_t dst_span = (size_t)(target.h - 1) * dst->stride * 4U + bytes;
  bool overlap = dst_addr <= src_addr ? src_addr - dst_addr < dst_span :
                                       dst_addr - src_addr < src_span;
  if (!overlap) {
    for (int32_t row = 0; row < target.h; ++row)
      memcpy(to + row * dst->stride, from + row * src->stride, bytes);
  } else if (dst->stride == src->stride) {
    int32_t step = dst_addr > src_addr ? -1 : 1;
    int32_t row = step < 0 ? target.h - 1 : 0;
    for (int32_t n = 0; n < target.h; ++n, row += step)
      memmove(to + row * dst->stride, from + row * src->stride, bytes);
  }
}
