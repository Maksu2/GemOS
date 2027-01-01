#ifndef GEMOS_WINDOW_ABI_H
#define GEMOS_WINDOW_ABI_H

#include <stdint.h>

/* Optional high bit of the icon/flags passed to SYS_window_open and SYS_canvas_open. */
#define GEMOS_WINDOW_UNICODE 0x40000000U
/* The program draws the title bar too: its area is the whole window, 40
 * points of bar above, the system's buttons in the last 90 of them. A press
 * on the bar outside the program's controls drags the window. Closing,
 * sizing and the edges stay with the system. */
#define GEMOS_WINDOW_UNIFIED 0x20000000U
#define GEMOS_WINDOW_BAR 40
#define GEMOS_WINDOW_BUTTONS 94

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
  GEMOS_WINDOW_COLORS = 12,     /* 0, 0, 0: the colours of the system changed */
  GEMOS_WINDOW_ANSWER = 11,     /* the answer to a sheet (sheet_abi.h), 0, 0 */
};

enum {
  GEMOS_DRAW_FILL = 1,
  GEMOS_DRAW_FRAME = 2,
  GEMOS_DRAW_TEXT = 3,
  GEMOS_DRAW_ICON = 4,
  GEMOS_DRAW_ROUND = 5,
  GEMOS_DRAW_CHROME = 6,
  GEMOS_DRAW_GHOST = 7,

  /* Controls, drawn by GemOS in one way for every program (GemOS 2.0).
   * value holds GEMOS_LOOK_*; the system adds the look under the pointer
   * and while pressed. */
  GEMOS_DRAW_BUTTON = 8,   /* text */
  GEMOS_DRAW_TOOL = 9,     /* a sign: its number in color */
  GEMOS_DRAW_ROW = 10,     /* the ground of a list row */
  GEMOS_DRAW_FIELD = 11,   /* text */
  GEMOS_DRAW_SEGMENT = 12, /* text: one part of a segmented control */
  GEMOS_DRAW_SWITCH = 13,
  GEMOS_DRAW_CHECK = 14,   /* text */
  GEMOS_DRAW_SLIDER = 15,  /* value: 0..1000 */
  GEMOS_DRAW_PROGRESS = 16, /* value: 0..1000 */
  GEMOS_DRAW_PULLDOWN = 17, /* text */
  GEMOS_DRAW_LABEL = 18,   /* text in the middle of h; value: a size, GEMOS_TEXT_* */
  GEMOS_DRAW_SIGN = 19,    /* value: GEMOS_SIGN_*; w is its size */
  GEMOS_DRAW_RING = 20,    /* value: radius */
  GEMOS_DRAW_SHEET = 21,   /* a question over the window: veil and sheet */
  GEMOS_DRAW_CANVAS = 22,  /* part of the window's pixels (canvas_abi.h); color: the
                            * first column and, from bit 16, the first row */
  GEMOS_DRAW_VEIL = 23,    /* value 0..255 of color over what is there */
  GEMOS_DRAW_LAST = 23,
};

/* value of the controls: a kind and flags */
#define GEMOS_LOOK_KIND 15U
enum { GEMOS_LOOK_PLAIN = 0, GEMOS_LOOK_MAIN = 1, GEMOS_LOOK_ASKS = 2, GEMOS_LOOK_RED = 3 };
#define GEMOS_LOOK_CHOSEN 16U  /* picked, on; in a field: all its text selected */
#define GEMOS_LOOK_OFF 32U     /* not available now */
#define GEMOS_LOOK_FOCUS 64U
#define GEMOS_LOOK_HINT 128U   /* the text of a field says what to write there */
#define GEMOS_LOOK_SEARCH 256U
#define GEMOS_LOOK_ROUND 512U  /* a check that is one of several */
#define GEMOS_LOOK_ALL 1023U

/* value of a label: a size in points, 256 for the strong cut, alignment */
#define GEMOS_TEXT_STRONG 256U
#define GEMOS_TEXT_MIDDLE 512U
#define GEMOS_TEXT_RIGHT 1024U

/* A sign is a number of kernel/gfx/signs_data.h; this asks for its own
 * colours instead of color. */
#define GEMOS_SIGN_COLOR 256U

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
  uint32_t value; /* font size for text, icon ID for an icon, GEMOS_LOOK_* */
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
