/* Signs: solid shapes of one colour, drawn from outlines
 * (kernel/gfx/signs_data.h, docs/design/page/icons.js). Programs and files
 * have signs in their own two shades; tools and buttons one in the ink of
 * the text next to it. */
#ifndef ICONS_H
#define ICONS_H

#include "primitives.h"
#include <gemos/signs.h>

extern const icon_t icon_terminal;
extern const icon_t icon_about;
extern const icon_t icon_textedit;
extern const icon_t icon_missing;
extern const icon_t icon_versions;
extern const icon_t icon_package;
extern const icon_t icon_floppy;
extern const icon_t icon_system;
extern const icon_t icon_setup;
extern const icon_t icon_disk;
extern const icon_t icon_cd;
extern const icon_t icon_paint;
extern const icon_t icon_photos;
extern const icon_t icon_richtext;
extern const icon_t icon_task;
extern const icon_t icon_settings;
extern const icon_t icon_hardware;
extern const icon_t icon_log;
extern const icon_t icon_usb;
extern const icon_t icon_folder;
extern const icon_t icon_files;
extern const icon_t icon_textfile;
extern const icon_t icon_generic_file;

/* x, y and size are points. */
void sign_draw(gfx_context_t *ctx, int x, int y, int size, unsigned sign, uint32_t ink);
/* In its own colours */
void sign_draw_color(gfx_context_t *ctx, int x, int y, int size, unsigned sign);
/* The same into a picture with one pixel a point */
void sign_draw_pixels(gfx_context_t *ctx, int x, int y, int size, unsigned sign,
                      uint32_t ink, bool color);

static inline void icon_draw(gfx_context_t *ctx, int x, int y, int size, const icon_t *icon) {
  sign_draw_color(ctx, x, y, size, icon->sign);
}

#endif /* ICONS_H */
