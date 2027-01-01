#ifndef WM_H
#define WM_H

#include "../../include/event.h"
#include "../../ui/cursor.h"
#include "../window/window.h"

/* Initialize the Window Manager with the main screen context */
void wm_init(gfx_context_t *ctx);

/* The part of the screen windows use, in logical pixels: between the
 * topbar and the dock. */
rect_t wm_work_area(void);

/* Window Management */
/* Puts the window inside the work area where it fits, and moves it off
 * another window's corner (cascade), then logs "[WM] Placed ...". */
void wm_add_window(window_t *win);
void wm_remove_window(window_t *win);

/* Focus */
void wm_focus_window(window_t *win); // Also brings to front
void wm_restore_window(window_t *win);
void wm_minimize_window(window_t *win);
window_t *wm_get_focused_window(void);

/* Rendering */
// Renders all windows in Z-order (painter's algorithm: back to front)
void wm_render_all(void);
/* Redraw the client areas of the app's visible windows. */
void wm_damage_app_clients(const struct app *app);

/* Input */
// Determine target window for event and dispatch
void wm_handle_event(event_t *event);

/* The cursor for the pointer at (x, y): a double arrow over an edge or a
 * corner that resizes a window and while one is resized, else the arrow. */
bool wm_client_hovered(const window_t *win, rect_t area);
/* The left button is down on this window */
bool wm_pressed(const window_t *win);
void wm_update_hover(int x, int y);
cursor_shape_t wm_pointer_shape(int x, int y);

/* A window is dragged by its title bar or resized: the pointer's moves go
 * to the window manager first, also over the dock. */
bool wm_grabs_pointer(void);

#endif /* WM_H */
