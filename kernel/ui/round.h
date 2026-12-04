#ifndef UI_ROUND_H
#define UI_ROUND_H

#include "../gfx/context.h"

#define UI_WINDOW_RADIUS 10
#define UI_WINDOW_CORNER_PIXELS (2 * UI_WINDOW_RADIUS)

typedef struct {
  uint32_t pixels[4][UI_WINDOW_CORNER_PIXELS][UI_WINDOW_CORNER_PIXELS];
} ui_window_corners_t;

void ui_round_init(void);
void ui_round_fill(gfx_context_t *ctx, rect_t area, int radius, uint32_t ink);
/* Preserve the underlying scene for the window's silhouette. The context
 * must have the same bounds for capture and finish. */
void ui_window_capture(gfx_context_t *ctx, rect_t area, ui_window_corners_t *saved);
void ui_window_finish(gfx_context_t *ctx, rect_t area, const ui_window_corners_t *saved, uint32_t edge);

#endif
