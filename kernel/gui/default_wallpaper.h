#ifndef DEFAULT_WALLPAPER_H
#define DEFAULT_WALLPAPER_H

#include "../gfx/context.h"

/* Largest modes selected by stage 2. The tables below hold physical pixels. */
#define DESKTOP_MAX_WIDTH 1920U
#define DESKTOP_MAX_HEIGHT 1080U

void default_wallpaper_prepare(unsigned width, unsigned height);
void default_wallpaper_draw(gfx_context_t *ctx);

#endif
