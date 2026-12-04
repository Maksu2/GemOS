/**
 * GemOS outline icons defined in kernel/gfx/icons.c.
 */

#ifndef ICONS_H
#define ICONS_H

#include "primitives.h"

/* Applications (dock, launchers, hosted-app console) */
extern const icon_t icon_terminal;
extern const icon_t icon_about;
extern const icon_t icon_textedit;

/* Dock fallback for apps without an icon */
extern const icon_t icon_missing;

/* Version Manager and packages: drawn only as outlines, like every icon
 * on screen (icon_draw_outline); they have no bitmap */
extern const icon_t icon_versions;
extern const icon_t icon_package;
extern const icon_t icon_floppy;
extern const icon_t icon_system;
extern const icon_t icon_setup; /* GemOS Setup: an arrow down into a disk */
extern const icon_t icon_disk;  /* a hard disk */
extern const icon_t icon_cd;
extern const icon_t icon_paint;
extern const icon_t icon_photos;
extern const icon_t icon_richtext;
extern const icon_t icon_task;
extern const icon_t icon_settings;
extern const icon_t icon_hardware;
extern const icon_t icon_log;
extern const icon_t icon_usb; /* a USB stick */

/* File explorer */
extern const icon_t icon_folder;
extern const icon_t icon_textfile;
extern const icon_t icon_generic_file;

/* Precompute outlines at the chosen display scale. Sizes are logical. */
void icons_init(void);
void icon_draw_ui(gfx_context_t *ctx, int x, int y, const icon_t *icon, uint32_t ink, int size);
void icon_draw_outline(gfx_context_t *ctx, int x, int y, const icon_t *icon,
                       uint32_t ink);

#endif /* ICONS_H */
