#ifndef GEMOS_WINDOW_ABI_H
#define GEMOS_WINDOW_ABI_H

#include <stdint.h>

/* Optional high bit of the icon/flags passed to SYS_window_open and SYS_canvas_open. */
#define GEMOS_WINDOW_UNICODE 0x40000000U

#define GEMOS_DRAW_LIMIT 192U
#define GEMOS_DRAW_TEXT_BYTES 128U
#define GEMOS_MENU_LIMIT 8U
#define GEMOS_MENU_LABEL_BYTES 32U
#define GEMOS_WINDOW_LIMIT 2048U

/* Graphics windows use the same 16-byte event record and wait syscall as
 * consoles. The three payload words depend on the event kind. */
enum {
  GEMOS_WINDOW_LEFT_PRESS = 3,  /* client x, client y, milliseconds */
  GEMOS_WINDOW_RIGHT_PRESS = 4, /* client x, client y, milliseconds */
  GEMOS_WINDOW_POINTER_MOVE = 5,
  GEMOS_WINDOW_LEFT_RELEASE = 6,
  GEMOS_WINDOW_RESIZE = 7,      /* client width, client height, 0 */
  GEMOS_WINDOW_MENU_ACTION = 8, /* action ID, 0, 0 */
  GEMOS_WINDOW_FS_CHANGED = 9,  /* 0, 0, 0: GemFS changed; read it again */
};

enum {
  GEMOS_DRAW_FILL = 1,
  GEMOS_DRAW_FRAME = 2,
  GEMOS_DRAW_TEXT = 3,
  GEMOS_DRAW_ICON = 4,
  GEMOS_DRAW_ROUND = 5,
  GEMOS_DRAW_CHROME = 6,
  GEMOS_DRAW_GHOST = 7,
};

enum {
  GEMOS_ICON_FOLDER = 1,
  GEMOS_ICON_TEXT = 2,
  GEMOS_ICON_PROGRAM = 3,
  GEMOS_ICON_FILE = 4,
  GEMOS_ICON_PACKAGE = 5,  /* a parcel: an app or a package */
  GEMOS_ICON_FLOPPY = 6,
  GEMOS_ICON_SYSTEM = 7,   /* the GemOS gem */
  GEMOS_ICON_VERSIONS = 8, /* Version Manager: a parcel and an arrow up */
  GEMOS_ICON_SETUP = 9,    /* GemOS Setup: an arrow down into a disk */
  GEMOS_ICON_DISK = 10,    /* a hard disk */
  GEMOS_ICON_CD = 11,      /* a CD */
  GEMOS_ICON_USB = 12,     /* a USB stick */
  GEMOS_ICON_PAINT = 13,   /* Paint */
  GEMOS_ICON_PHOTOS = 14,
  GEMOS_ICON_RICH_TEXT = 15,
};

typedef struct {
  uint32_t kind;
  int32_t x, y, w, h;
  uint32_t color;
  uint32_t value; /* font size for text, icon ID for an icon */
  char text[GEMOS_DRAW_TEXT_BYTES];
} gemos_draw_command_t;

typedef struct {
  uint32_t action;
  char label[GEMOS_MENU_LABEL_BYTES];
} gemos_menu_item_t;

typedef struct {
  int32_t x, y;
  uint32_t count; /* zero dismisses an owned menu */
  gemos_menu_item_t items[GEMOS_MENU_LIMIT];
} gemos_window_menu_t;

#endif
