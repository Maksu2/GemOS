#ifndef GEMOS_PHOTOS_LAUNCHER_H
#define GEMOS_PHOTOS_LAUNCHER_H
int photos_launch(const char *path);
int photos_set_wallpaper(const char *path);
int photos_restore_wallpaper(const char *path);
void photos_init(void);
#endif
