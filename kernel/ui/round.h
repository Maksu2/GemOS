#ifndef UI_ROUND_H
#define UI_ROUND_H

#include "../gfx/context.h"

#define UI_WINDOW_RADIUS 12
#define UI_WINDOW_CORNER_PIXELS (2 * UI_WINDOW_RADIUS)

/* Corners to round, for ui_round_part */
#define UI_TOP_LEFT 1U
#define UI_TOP_RIGHT 2U
#define UI_BOTTOM_LEFT 4U
#define UI_BOTTOM_RIGHT 8U

typedef struct {
  uint32_t pixels[4][UI_WINDOW_CORNER_PIXELS][UI_WINDOW_CORNER_PIXELS];
} ui_window_corners_t;

void ui_round_init(void);
void ui_round_fill(gfx_context_t *ctx, rect_t area, int radius, uint32_t ink);
void ui_round_part(gfx_context_t *ctx, rect_t area, int radius, unsigned corners, uint32_t ink);
/* A line along the inside of a rounded box, width points thick */
void ui_round_ring(gfx_context_t *ctx, rect_t area, int radius, int width, uint32_t ink);
/* One colour over everything in the box: alpha 0..255 */
void ui_round_veil(gfx_context_t *ctx, rect_t area, int radius, uint32_t ink, uint8_t alpha);

/* A soft shadow: how far it reaches around the box, how much lower it lies
 * and how dark it is under the box. What the box covers is left out. */
typedef struct {
  uint8_t reach, drop, alpha;
} ui_shadow_t;

extern const ui_shadow_t ui_shadow_window, ui_shadow_back, ui_shadow_menu, ui_shadow_sheet,
    ui_shadow_start, ui_shadow_dock, ui_shadow_knob;

void ui_shadow(gfx_context_t *ctx, rect_t area, int radius, const ui_shadow_t *shadow);
/* Where it paints, the box included */
rect_t ui_shadow_bounds(rect_t area, const ui_shadow_t *shadow);

/* Preserve the underlying scene for the window's silhouette. The context
 * must have the same bounds for capture and finish. */
void ui_window_capture(gfx_context_t *ctx, rect_t area, ui_window_corners_t *saved);
void ui_window_finish(gfx_context_t *ctx, rect_t area, const ui_window_corners_t *saved, uint32_t edge);

#endif
