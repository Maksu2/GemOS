#include "scanline.h"
#include <string.h>
#include "font_mem.h"

#define V_OVERSAMPLE 4
#define SUBPIXEL_SHIFT 0

void rasterizer_init(rasterizer_t *r, int width, int height, uint8_t *buffer) {
  if (!r)
    return;
  r->width = width;
  r->height = height;
  r->buffer = buffer;
  r->max_edges = MAX_EDGES;
  r->edges = (edge_t *)font_alloc(r->max_edges * sizeof(edge_t));
  r->edge_count = 0;
}

void rasterizer_clear(rasterizer_t *r) {
  if (!r)
    return;
  r->edge_count = 0;
  if (r->buffer) {
    memset(r->buffer, 0, r->width * r->height);
  }
}

static void add_edge(rasterizer_t *r, float x0, float y0, float x1, float y1) {
  if (r->edge_count >= r->max_edges)
    return;

  /* Horizontal edges don't contribute to scanline intersections */
  if (y0 == y1)
    return;

  edge_t *e = &r->edges[r->edge_count++];
  if (y0 < y1) {
    e->x0 = x0;
    e->y0 = y0;
    e->x1 = x1;
    e->y1 = y1;
    e->winding = 1;
  } else {
    e->x0 = x1;
    e->y0 = y1;
    e->x1 = x0;
    e->y1 = y0;
    e->winding = -1;
  }
}

static void decompose_quad(rasterizer_t *r, float x0, float y0, float cx,
                           float cy, float x1, float y1, int depth) {
  if (depth > 4) {
    add_edge(r, x0, y0, x1, y1);
    return;
  }

  // Midpoints
  float m01x = (x0 + cx) * 0.5f;
  float m01y = (y0 + cy) * 0.5f;
  float m12x = (cx + x1) * 0.5f;
  float m12y = (cy + y1) * 0.5f;
  float m012x = (m01x + m12x) * 0.5f;
  float m012y = (m01y + m12y) * 0.5f;

  decompose_quad(r, x0, y0, m01x, m01y, m012x, m012y, depth + 1);
  decompose_quad(r, m012x, m012y, m12x, m12y, x1, y1, depth + 1);
}

/*
 * Correct Decomposer logic
 */
static void add_contour_robust(rasterizer_t *r, tt_glyph_t *glyph, int start,
                               int end, float sx, float sy, float ox,
                               float oy) {
  int count = end - start + 1;

  /* Iterator */
  int i = 0;

  /* Current position (virtual on-curve) */
  float cx, cy;

  /* Determine initial P */
  if (glyph->points[start].on_curve) {
    cx = glyph->points[start].x * sx + ox;
    cy = glyph->points[start].y * sy + oy;
    i = 1;
  } else {
    if (glyph->points[end].on_curve) {
      cx = glyph->points[end].x * sx + ox;
      cy = glyph->points[end].y * sy + oy;
      i = 0; // We start processing from 0
    } else {
      // Both off, start at mid
      float x0 = glyph->points[start].x;
      float y0 = glyph->points[start].y;
      float xe = glyph->points[end].x;
      float ye = glyph->points[end].y;
      cx = ((x0 + xe) * 0.5f) * sx + ox;
      cy = ((y0 + ye) * 0.5f) * sy + oy;
      i = 0;
    }
  }

  float start_x = cx, start_y = cy;

  /* Process all points */
  int pts_processed = 0;
  while (pts_processed < count) {
    int idx = start + (i % count);
    int idx_next = start + ((i + 1) % count);

    bool on = glyph->points[idx].on_curve;
    float px = glyph->points[idx].x * sx + ox;
    float py = glyph->points[idx].y * sy + oy;

    /* Vertical Snapping (Pseudo-Hinting) */
    /* Snap to nearest pixel Y to sharpen horizontal lines */
    py = (float)((int)(py + 0.5f));

    if (on) {
      add_edge(r, cx, cy, px, py);
      cx = px;
      cy = py;
      i++;
      pts_processed++;
    } else {
      // Bezier Control Point
      float nx, ny;
      bool next_on = glyph->points[idx_next].on_curve;

      if (next_on) {
        nx = glyph->points[idx_next].x * sx + ox;
        ny = glyph->points[idx_next].y * sy + oy;
        decompose_quad(r, cx, cy, px, py, nx, ny, 0);
        cx = nx;
        cy = ny;
        i += 2; // Consumed control & next
        pts_processed += 2;
      } else {
        // Next is also Control -> Virtual On-Curve at midpoint
        float mx = glyph->points[idx_next].x * sx + ox;
        float my = glyph->points[idx_next].y * sy + oy;

        float midx = (px + mx) * 0.5f;
        float midy = (py + my) * 0.5f;

        decompose_quad(r, cx, cy, px, py, midx, midy, 0);
        cx = midx;
        cy = midy;
        i++; // Consumed only current control
        pts_processed++;
      }
    }
  }

  // Close loop
  add_edge(r, cx, cy, start_x, start_y);
}

/*
 * Rasterization Pass
 */

/* Where a scanline crosses the outline */
typedef struct {
  float x;
  int winding;
} crossing_t;

static void sort_crossings(crossing_t *c, int count) {
  for (int i = 1; i < count; ++i) {
    crossing_t moved = c[i];
    int j = i;

    for (; j > 0 && c[j - 1].x > moved.x; --j) {
      c[j] = c[j - 1];
    }
    c[j] = moved;
  }
}

static void add_ink(rasterizer_t *r, int x, int y, uint32_t amount) {
  if (x < 0 || x >= r->width) {
    return;
  }
  uint8_t *pixel = &r->buffer[y * r->width + x];
  uint32_t ink = *pixel + amount;
  *pixel = ink > 255U ? 255U : (uint8_t)ink;
}

/* Ink from x_start to x_end on one of the V_OVERSAMPLE lines of row y */
static void fill_span(rasterizer_t *r, int y, float x_start, float x_end) {
  const int line = 255 / V_OVERSAMPLE; /* what a whole pixel gets from it */
  int first = (int)x_start;
  int last = (int)x_end;

  if (first == last) {
    add_ink(r, first, y, (uint32_t)((x_end - x_start) * line));
    return;
  }
  add_ink(r, first, y, (uint32_t)(((first + 1) - x_start) * line));
  add_ink(r, last, y, (uint32_t)((x_end - last) * line));
  for (int x = first + 1; x < last; ++x) {
    add_ink(r, x, y, (uint32_t)line);
  }
}

/* A level stretch of the outline: a straight edge, or the top or bottom of a
 * curve, whose control points are level with it. */
typedef struct {
  float y;
  float from, to;
  bool rightwards;
} level_t;

static int snap(float y) { return (int)(y + 0.5f); }

/*
 * The snapping above puts both edges of a horizontal stroke on whole pixels.
 * On a stroke thinner than a pixel they may meet, and it is gone: at 12 px,
 * the size of the Terminal, t and f lost their bars. One edge of such a stroke
 * moves on by a pixel. It is the lower one, so that letters keep a common
 * height, but the upper one on the baseline.
 */
static void keep_thin_strokes(tt_glyph_t *glyph, float sy, float oy) {
  tt_point_t *points = glyph->points;
  level_t *levels;
  int count = 0;
  float area = 0.0f;

  if (glyph->point_count <= 0) return;
  levels = (level_t *)font_alloc((size_t)glyph->point_count * sizeof(level_t));
  if (!levels) return;
  for (int c = 0; c < glyph->contour_count; ++c) {
    int start = c == 0 ? 0 : glyph->contours[c - 1] + 1;
    int end = glyph->contours[c];

    for (int i = start; i <= end; ++i) {
      const tt_point_t *a = &points[i];
      const tt_point_t *b = &points[i == end ? start : i + 1];

      area += a->x * b->y - b->x * a->y;
      if (a->y == b->y && a->x != b->x) {
        levels[count++] = (level_t){a->y, a->x < b->x ? a->x : b->x,
                                    a->x < b->x ? b->x : a->x, a->x < b->x};
      }
    }
  }

  /* Ink is on one side of the outline: on a clockwise one, below what runs to
   * the right. */
  bool upper_runs_right = area < 0.0f;
  for (int i = 0; i < count; ++i) {
    const level_t *lower = &levels[i];
    const level_t *upper = NULL;

    if (lower->rightwards == upper_runs_right) continue;
    for (int j = 0; j < count; ++j) {
      const level_t *l = &levels[j];

      if (l->rightwards == upper_runs_right && l->y > lower->y &&
          l->from < lower->to && l->to > lower->from &&
          (!upper || l->y < upper->y)) {
        upper = l;
      }
    }
    if (!upper) continue;

    int row = snap(lower->y * sy + oy);
    if (snap(upper->y * sy + oy) != row) continue;
    bool on_baseline = row == snap(oy);
    float edge = on_baseline ? upper->y : lower->y;
    float moved = ((float)(on_baseline ? row - 1 : row + 1) - oy) / sy;
    for (int p = 0; p < glyph->point_count; ++p) {
      if (points[p].y == edge) points[p].y = moved;
    }
  }
  font_free(levels);
}

void rasterizer_draw_glyph(rasterizer_t *r, tt_glyph_t *glyph, float scale_x,
                           float scale_y, float offset_x, float offset_y) {
  if (!r || !glyph)
    return;

  r->edge_count = 0;
  keep_thin_strokes(glyph, scale_y, offset_y);

  /* 1. Decompose to edges */
  for (int c = 0; c < glyph->contour_count; c++) {
    int start = (c == 0) ? 0 : (glyph->contours[c - 1] + 1);
    int end = glyph->contours[c];
    add_contour_robust(r, glyph, start, end, scale_x, scale_y, offset_x,
                       offset_y);
  }

  /* Scan only rows that can cross an edge. Use the flattened outline
   * itself for the bounds, keeping the original subpixel sample positions. */
  if (!r->edge_count) return;
  float top = r->edges[0].y0, bottom = top;
  for (int i = 0; i < r->edge_count; ++i) {
    const edge_t *edge = &r->edges[i];
    float low = edge->y0 < edge->y1 ? edge->y0 : edge->y1;
    float high = edge->y0 > edge->y1 ? edge->y0 : edge->y1;
    if (low < top) top = low;
    if (high > bottom) bottom = high;
  }
  if (bottom <= 0.0f || top >= (float)r->height) return;
  int first = top > 0.0f ? (int)(top * V_OVERSAMPLE) : 0;
  int end = r->height * V_OVERSAMPLE;
  if (bottom < (float)r->height) {
    int last = (int)(bottom * V_OVERSAMPLE) + 1;
    if (last < end) end = last;
  }

  crossing_t *crossings =
      (crossing_t *)font_alloc((size_t)r->edge_count * sizeof(crossing_t));
  if (!crossings) return;
  for (int sy = first; sy < end; sy++) {
    float y_scan = (float)sy / V_OVERSAMPLE + (0.5f / V_OVERSAMPLE);
    int count = 0;

    for (int i = 0; i < r->edge_count; i++) {
      const edge_t *e = &r->edges[i];

      if (e->y0 <= y_scan && e->y1 > y_scan) {
        float t = (y_scan - e->y0) / (e->y1 - e->y0);

        crossings[count].x = e->x0 + t * (e->x1 - e->x0);
        crossings[count++].winding = e->winding;
      }
    }
    sort_crossings(crossings, count);

    /* Ink wherever the outline winds around, however often: with every
     * other span instead, two strokes would cut a hole where they meet. */
    int winding = 0;
    float start = 0.0f;
    for (int i = 0; i < count; ++i) {
      if (winding == 0) start = crossings[i].x;
      winding += crossings[i].winding;
      if (winding == 0) fill_span(r, sy / V_OVERSAMPLE, start, crossings[i].x);
    }
  }

  font_free(crossings);
}
