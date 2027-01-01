#ifndef USER_DRAW_H
#define USER_DRAW_H

#include "window/window.h"
#include <gemos/window_abi.h>

const icon_t *user_draw_icon(uint32_t id);
bool user_draw_valid(const gemos_draw_command_t *commands, uint32_t count);
rect_t user_draw_hover(const window_t *win, const gemos_draw_command_t *commands,
                       uint32_t count, int x, int y);
/* pixels: what GEMOS_DRAW_CANVAS shows, or NULL */
void user_draw_render(window_t *win, const gemos_draw_command_t *commands,
                      uint32_t count, const uint32_t *pixels, uint32_t width, uint32_t height);

#endif
