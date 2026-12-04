#include "default_wallpaper.h"
#include "../../drivers/serial.h"
#include "../ui/theme.h"
#include "../ui/dock/dock.h"
#include "../ui/ui_scale.h"

/* Flat facets from the launcher mockup. Cache their spans once per mode. */
typedef struct { int x, y; } point_t;
typedef struct { point_t vertices[3]; uint32_t color; } facet_t;
typedef struct { uint16_t from, to; } span_t;

#define TOP_L {-175, -256}
#define TOP_R {175, -256}
#define SHOULDER_L {-275, -144}
#define SHOULDER_R {275, -144}
#define INSIDE_L {-113, -144}
#define INSIDE_R {113, -144}
#define BOTTOM {0, 194}

/* Coordinates are twice the reference CSS pixels relative to centre. */
static const facet_t crystal[] = {
    {{TOP_L, TOP_R, INSIDE_R}, 0x3B536B},
    {{TOP_L, INSIDE_R, INSIDE_L}, 0x3B536B},
    {{SHOULDER_L, TOP_L, INSIDE_L}, 0x32475C},
    {{TOP_R, SHOULDER_R, INSIDE_R}, 0x2D4055},
    {{SHOULDER_L, INSIDE_L, BOTTOM}, 0x2B3D51},
    {{INSIDE_L, INSIDE_R, BOTTOM}, 0x384F67},
    {{INSIDE_R, SHOULDER_R, BOTTOM}, 0x283A4C},
};

#define FACETS (sizeof(crystal) / sizeof(crystal[0]))
static span_t spans[DESKTOP_MAX_HEIGHT][FACETS];
static int crystal_top, crystal_bottom;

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
  if (x[0] < 0) x[0] = 0;
  if (x[1] < 0) x[1] = 0;
  return x[0] < x[1] ? (span_t){x[0], x[1]} : (span_t){x[1], x[0]};
}

void default_wallpaper_prepare(unsigned width, unsigned height) {
  int work_height = (int)height - DOCK_HEIGHT * ui_scale;
  int sx = (int)width * 1024 / 800;
  int sy = work_height * 1024 / 556;
  int scale = sx > sy ? sx : sy;
  int cx = (int)width / 2, cy = work_height / 2;
  crystal_top = cy - 256 * scale / 2048;
  crystal_bottom = cy + 194 * scale / 2048;
  if (crystal_top < 0) crystal_top = 0;
  if (crystal_bottom > (int)height) crystal_bottom = (int)height;
  for (unsigned i = 0; i < FACETS; ++i) {
    point_t v[3];
    for (unsigned j = 0; j < 3; ++j) {
      point_t ref = crystal[i].vertices[j];
      v[j] = (point_t){cx + ref.x * scale / 2048, cy + ref.y * scale / 2048};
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
    fill(line, r.x, right, UI_DESKTOP);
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
