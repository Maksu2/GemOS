#ifndef GFX_PRIMITIVES_H
#define GFX_PRIMITIVES_H

#include "context.h"
#include <stdint.h>

/* A program's or a file's sign (icons.h) */
typedef struct {
  uint8_t sign;
} icon_t;

/* Colors (0xRRGGBB) */
#define COLOR_BLACK 0x000000
#define COLOR_WHITE 0xFFFFFF
#define COLOR_RED 0xFF0000
#define COLOR_GREEN 0x00FF00
#define COLOR_BLUE 0x0000FF

/* Draw a single pixel with clipping */
void gfx_put_pixel(gfx_context_t *ctx, int x, int y, uint32_t color);

/* Draw a line (Bresenham) */
void gfx_draw_line(gfx_context_t *ctx, int x0, int y0, int x1, int y1,
                   uint32_t color);

/* Fill a rectangle with color (clipped) */
void gfx_fill_rect(gfx_context_t *ctx, int x, int y, int w, int h,
                   uint32_t color);

/* Draw a rectangle outline (clipped) */
void gfx_draw_rect(gfx_context_t *ctx, int x, int y, int w, int h,
                   uint32_t color);

/* Fill a circle (clipped) */
void gfx_fill_circle(gfx_context_t *ctx, int cx, int cy, int radius,
                     uint32_t color);

/* Fill a rectangle with a vertical gradient (top_color → bottom_color) */
void gfx_gradient_rect_v(gfx_context_t *ctx, int x, int y, int w, int h,
                         uint32_t top_color, uint32_t bottom_color);

/* alpha 0..255 of a colour over another, both 0xRRGGBB */
static inline uint32_t gfx_blend(uint32_t under, uint32_t over, uint32_t alpha) {
  uint32_t a = alpha + (alpha >> 7), b = 256U - a;
  return (((under & 0xff00ffU) * b + (over & 0xff00ffU) * a) >> 8 & 0xff00ffU) |
         (((under & 0xff00U) * b + (over & 0xff00U) * a) >> 8 & 0xff00U);
}

void aa_blend_pixel(gfx_context_t *ctx, int x, int y, uint32_t color, uint8_t alpha);

#endif /* GFX_PRIMITIVES_H */
