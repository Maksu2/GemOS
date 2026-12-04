#ifndef GEMOS_CANVAS_UI_H
#define GEMOS_CANVAS_UI_H

#include <gemos/canvas.h>
#include "../../kernel/ui/theme.h"

static inline void canvas_ui_field(const gemos_surface_t *surface, gemos_canvas_rect_t r,
                                   uint32_t edge) {
  gemos_draw_round(surface, r, UI_GHOST_RADIUS, edge);
  gemos_draw_round(surface, (gemos_canvas_rect_t){r.x + 1, r.y + 1, r.w - 2, r.h - 2},
                   UI_GHOST_RADIUS - 1, UI_PAPER);
}

static inline void canvas_ui_separator(const gemos_surface_t *surface, int x) {
  gemos_draw_fill(surface, (gemos_canvas_rect_t){x, 8, 1, 22}, UI_RULE);
}

#endif
