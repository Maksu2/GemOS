#ifndef FONT_H
#define FONT_H

#include "../context.h"
#include <stdbool.h>
#include <stdint.h>

/* Letters baked on the host (assets/ui.gfb, docs/design/bake_ui.py). A size
 * is a number of points, with FONT_BOLD for the strong cut: UI_* in
 * ui/theme.h. A size that was not baked gets the nearest one. */
#define FONT_BOLD 256

void font_init(const uint8_t *data);

bool font_line_visible(const gfx_context_t *ctx, int y, int size);

/* y is the top of the line */
void font_draw_text(gfx_context_t *ctx, int x, int y, const char *text,
                    int size, uint32_t color);

/* Into a picture of pixels: one pixel a point whatever the screen has */
void font_draw_pixels(gfx_context_t *ctx, int x, int y, const char *text,
                      int size, uint32_t color);

/* Logical width of the first line of text as font_draw_text draws it */
int font_text_width(const char *text, int size);

/* How many of the first bytes of a line fit in width points, and how wide
 * they are */
int font_text_fit(const char *text, int bytes, int size, int width, int *used);

/* One line, clipped to width logical pixels and shortened with an ellipsis. */
void font_draw_text_fit(gfx_context_t *ctx, int x, int y, const char *text,
                        int size, uint32_t color, int width);

/* One line in a box, its capitals in the middle of the height. align:
 * 0 left, 1 middle, 2 right. Returns where the text ends. */
int font_label(gfx_context_t *ctx, rect_t box, const char *text, int size,
               uint32_t color, int align);
int font_label_pixels(gfx_context_t *ctx, rect_t box, const char *text, int size,
                      uint32_t color, int align);

/* One character of the fixed-width typeface centred in a cell. */
void font_draw_cell(gfx_context_t *ctx, int x, int y, int cell_w, uint32_t c,
                    int size, uint32_t color);

#endif /* FONT_H */
