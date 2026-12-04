#ifndef WALLPAPER_H
#define WALLPAPER_H

#include <gemos/wallpaper_abi.h>

void wallpaper_restore(void);
int wallpaper_apply(const gemos_wallpaper_t *image, const char *path);
int wallpaper_clear(void);

#endif
