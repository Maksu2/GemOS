#include "default_wallpaper.h"
#include "../../drivers/serial.h"

/* A faceted crystal on a navy sky. Coordinates are relative to the centre
 * of an 800x600 reference screen. A common scale keeps the silhouette
 * intact on widescreen displays. Edge intersections and sky colors are
 * calculated once; drawing a dirty region only fills its horizontal spans. */
typedef struct { int x, y; } point_t;
typedef struct { point_t vertices[3]; uint32_t color; } facet_t;
typedef struct { uint16_t from, to; } span_t;

#define TOP {0, -142}
#define SHOULDER_L {-99, -46}
#define SHOULDER_R {99, -46}
#define CROWN {0, -65}
#define CENTRE {0, 29}
#define BASE_L {-76, 79}
#define BASE_R {76, 79}
#define BOTTOM {0, 147}

static const facet_t crystal[] = {
    {{TOP, SHOULDER_L, CROWN}, 0x3a566f},
    {{TOP, CROWN, SHOULDER_R}, 0x2b4059},
    {{SHOULDER_L, CROWN, CENTRE}, 0x45647b},
    {{CROWN, SHOULDER_R, CENTRE}, 0x365068},
    {{SHOULDER_L, CENTRE, BASE_L}, 0x2d485f},
    {{CENTRE, SHOULDER_R, BASE_R}, 0x22394f},
    {{BASE_L, CENTRE, BOTTOM}, 0x314e64},
    {{CENTRE, BASE_R, BOTTOM}, 0x20364e},
};

#define FACETS (sizeof(crystal) / sizeof(crystal[0]))
static uint32_t sky[DESKTOP_MAX_HEIGHT];
static span_t spans[DESKTOP_MAX_HEIGHT][FACETS];
static int crystal_top, crystal_bottom;

static uint32_t blend(uint32_t a, uint32_t b, unsigned n, unsigned d) {
  uint32_t color = 0;
  for (unsigned shift = 0; shift < 24; shift += 8) {
    unsigned x = (a >> shift) & 255U;
    unsigned y = (b >> shift) & 255U;
    color |= ((x * (d - n) + y * n) / d) << shift;
  }
  return color;
}

static span_t intersect_triangle(const point_t *v, int line) {
  int x[2], count = 0;
  for (int i = 0; i < 3; ++i) {
    point_t a = v[i], b = v[(i + 1) % 3];
    if (a.y > b.y) {
      point_t swap = a;
      a = b;
      b = swap;
    }
    if (line >= a.y && line < b.y) {
      x[count++] = a.x + (line - a.y) * (b.x - a.x) / (b.y - a.y);
    }
  }
  if (count != 2) {
    return (span_t){0, 0};
  }
  return x[0] < x[1] ? (span_t){x[0], x[1]} : (span_t){x[1], x[0]};
}

void default_wallpaper_prepare(unsigned width, unsigned height) {
  unsigned mid = height / 2;
  for (unsigned y = 0; y < height; ++y) {
    sky[y] = y < mid ? blend(0x121b2d, 0x1d2945, y, mid)
                     : blend(0x1d2945, 0x111a2b, y - mid, height - mid);
  }
  int scale = (int)(width < height ? width : height);
  int cx = (int)width / 2, cy = (int)height * 51 / 100;
  crystal_top = cy - 142 * scale / 600;
  crystal_bottom = cy + 147 * scale / 600;
  for (unsigned i = 0; i < FACETS; ++i) {
    point_t v[3];
    for (unsigned j = 0; j < 3; ++j) {
      point_t ref = crystal[i].vertices[j];
      v[j] = (point_t){cx + ref.x * scale / 600, cy + ref.y * scale / 600};
    }
    for (int y = crystal_top; y < crystal_bottom; ++y) {
      spans[y][i] = intersect_triangle(v, y);
    }
  }
  serial_print("[GFX] Built-in wallpaper prepared\n");
}

static void fill(uint32_t *line, int from, int to, uint32_t color) {
  for (int x = from; x < to; ++x) {
    line[x] = color;
  }
}

void default_wallpaper_draw(gfx_context_t *ctx) {
  const rect_t r = ctx->clip_rect;
  int right = r.x + r.w;
  uint32_t *line = ctx->framebuffer + (unsigned)r.y * (ctx->pitch / 4U);
  for (int y = r.y; y < r.y + r.h; ++y) {
    fill(line, r.x, right, sky[y]);
    if (y >= crystal_top && y < crystal_bottom) {
      for (unsigned i = 0; i < FACETS; ++i) {
        const span_t span = spans[y][i];
        int from = span.from > r.x ? span.from : r.x;
        int to = span.to < right ? span.to : right;
        fill(line, from, to, crystal[i].color);
      }
    }
    line += ctx->pitch / 4U;
  }
}
