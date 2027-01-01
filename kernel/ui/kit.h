#ifndef UI_KIT_H
#define UI_KIT_H

/* The controls of GemOS 2.0, one drawing of each for the desktop, the
 * programs in the kernel and, through their drawing commands, the programs
 * outside it. docs/design/page/look.js is the model. */

#include "../gfx/context.h"
#include "../gfx/font/font.h"
#include "../gfx/icons.h"
#include "round.h"
#include "theme.h"
#include <gemos/window_abi.h>

/* state: 0, 1 under the pointer, 2 pressed */
void ui_button(gfx_context_t *ctx, rect_t r, const char *text, unsigned look, int state);
int ui_button_width(const char *text);
/* A small square with a sign in it */
void ui_tool(gfx_context_t *ctx, rect_t r, unsigned sign, unsigned look, int state);
/* A row of a list: under the pointer or chosen */
void ui_row(gfx_context_t *ctx, rect_t r, unsigned look, int state);
void ui_field(gfx_context_t *ctx, rect_t r, const char *text, unsigned look, int state);
void ui_segment(gfx_context_t *ctx, rect_t r, const char *text, unsigned look, int state);
void ui_switch(gfx_context_t *ctx, rect_t r, unsigned look, int state);
void ui_check(gfx_context_t *ctx, rect_t r, const char *text, unsigned look, int state);
void ui_slider(gfx_context_t *ctx, rect_t r, unsigned promille, int state);
void ui_progress(gfx_context_t *ctx, rect_t r, unsigned promille);
void ui_pulldown(gfx_context_t *ctx, rect_t r, const char *text, unsigned look, int state);
void ui_rule(gfx_context_t *ctx, int x, int y, int w);
/* A question over a window: veil, shadow and the white sheet */
void ui_sheet(gfx_context_t *ctx, rect_t window, rect_t sheet);

#endif
