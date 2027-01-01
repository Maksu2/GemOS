#ifndef WINDOW_H
#define WINDOW_H

#include "../../gfx/context.h"
#include "../../gfx/primitives.h"
#include "../../gfx/rect.h"
#include <stdbool.h>

#define WINDOW_FLAG_NONE 0x00
#define WINDOW_FLAG_MODAL 0x01
#define WINDOW_FLAG_NO_RESIZE 0x02
#define WINDOW_FLAG_NO_DOCK 0x04
/* The program draws the whole window, its title bar too; the window manager
 * adds only the buttons on the right. */
#define WINDOW_FLAG_UNIFIED 0x08
/* Dark whatever the system: a terminal */
#define WINDOW_FLAG_NIGHT 0x10

/* Window chrome in logical pixels: a border around the whole window and a
 * title bar below the top border. The client area is what is left. */
#define WINDOW_BORDER_W 1
#define WINDOW_TITLE_BAR_H 39 /* with the border: UI_BAR_HEIGHT */

typedef struct window {
  char title[32];
  uint32_t flags;

  int x;
  int y;
  int width;
  int height;
  /* the smallest frame a drag of an edge or corner leaves (resizable
   * windows; 0 takes the window manager's default) */
  int min_width;
  int min_height;

  // Geometry
  rect_t frame_rect;  // Total area including border
  rect_t client_rect; // Inner area for content

  // State
  bool visible;
  bool focused;
  bool minimized;
  bool maximized;
  rect_t restore_rect; // To restore size/pos after maximize

  // App Link
  struct app *app; // Forward declared implicitly or explicit
  const icon_t *icon; /* Optional override for a hosted window */
  void *user_data;
  rect_t (*client_hover)(struct window *owner, int x, int y);
  void (*show_actions)(struct window *owner, int x, int y);
  /* Unified windows: whether the program has a control at this point of the
   * title bar. Elsewhere a press there drags the window. */
  bool (*bar_control)(struct window *owner, int x, int y);

  // Graphics Context
  gfx_context_t ctx;

  // Linked List for Z-Order
  struct window *prev;
  struct window *next;

} window_t;

// Helpers

/* Initialize a window structure.
 * Calculates frame_rect and client_rect based on x,y,w,h.
 * Sets up the graphics context.
 */
/* Initialize a window structure. */
void window_init(window_t *win, int x, int y, int w, int h);

/* Set window title */
void window_set_title(window_t *win, const char *title);

/* Called when window is moved/resized (internal helper mostly) */
void window_update_rects(window_t *win);

#endif /* WINDOW_H */
