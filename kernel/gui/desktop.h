#ifndef DESKTOP_H
#define DESKTOP_H

#include "../gfx/context.h"

void desktop_prepare(unsigned width, unsigned height);

/* Draw the desktop background */
void desktop_draw(gfx_context_t *ctx);
void desktop_set_wallpaper(uint32_t *pixels, uint32_t width, uint32_t height);

bool desktop_has_picture(void);
/* The picture small, as it lies on the screen */
void desktop_draw_small(gfx_context_t *ctx, rect_t r);

#endif /* DESKTOP_H */
