#include "wm.h"
#include "../../../drivers/serial.h"
#include "../../../drivers/vbe.h" /* For screen size */
#include "../../app/app.h"
#include "../../gfx/font/font.h"
#include "../../gfx/primitives.h"
#include "../../ui/dock/dock.h"
#include "../../ui/focus.h"
#include "../../ui/menu.h"
#include "../../ui/theme.h"
#include "../../ui/ui_scale.h"
#include "../../include/gui_loop.h"
#include "../../setup/setup.h"
#include "../sheet.h"
#include "../topbar/topbar.h"
#include "../../ui/kit.h"
#include "../../ui/round.h"
#include "../../gfx/icons.h"
#include <stddef.h>


// Global state
static window_t *windows_head = NULL; // Bottom-most window
static window_t *windows_tail = NULL; // Top-most window in the stack
static window_t *focused_window = NULL;
static gfx_context_t *wm_screen_ctx = NULL;

/* Dragging State */
static bool wm_is_dragging = false;
static int wm_drag_offset_x = 0;
static int wm_drag_offset_y = 0;

/* The window that got the last button press: its app gets the release
 * too, wherever it happens, so a drag inside the window always ends */
static window_t *wm_press_window = NULL;
static window_t *hover_window;
static int hover_control = -1;
static rect_t hover_client;

/* Resizing: a press on an edge or corner of the focused, resizable window
 * moves those edges with the pointer until the button is released. */
enum {
  WM_EDGE_LEFT = 1,
  WM_EDGE_RIGHT = 2,
  WM_EDGE_TOP = 4,
  WM_EDGE_BOTTOM = 8,
};
static int wm_resize_edges = 0; /* the edges dragged, 0: no resize */
static int wm_resize_start_x = 0;
static int wm_resize_start_y = 0;
static rect_t wm_resize_from;

/* Placement */
#define WM_CASCADE_STEP 24  /* a new window on another one's corner moves */
#define WM_CASCADE_TRIES 8
#define WM_CORNER_NEAR 8    /* corners closer than this are the same */
#define WM_KEEP_VISIBLE 64  /* a dragged window keeps this much on screen */

/* An edge can be grabbed this far inside the frame and outside it; on an
 * edge this close to a corner the press takes the corner. The inside part
 * stays clear of the title bar controls. */
#define WM_RESIZE_INSIDE 3
#define WM_RESIZE_OUTSIDE 4
#define WM_RESIZE_CORNER 12
/* The smallest frame of a resizable window that sets no minimum */
#define WM_MIN_WIDTH 320
#define WM_MIN_HEIGHT 200

/* ===========================================================================
 * Window Decoration Constants
 * =========================================================================*/

/* Title Bar (kernel/gui/window/window.h) */
#define TITLE_BAR_H WINDOW_TITLE_BAR_H
#define BORDER_W WINDOW_BORDER_W

/* Title bar controls. Drawing and hit testing share these positions. */
#define BTN_SIZE 26
#define BTN_PACE 27
#define BTN_EDGE 10

/* "[WM] <what> x= y= w= h=", read by tools/smoke.py */
static void wm_log_rect(const char *what, rect_t rect) {
  serial_print(what);
  serial_print(" x=");
  serial_print_dec((uint32_t)rect.x);
  serial_print(" y=");
  serial_print_dec((uint32_t)rect.y);
  serial_print(" w=");
  serial_print_dec((uint32_t)rect.w);
  serial_print(" h=");
  serial_print_dec((uint32_t)rect.h);
  serial_print("\n");
}

void wm_init(gfx_context_t *ctx) {
  if (!ctx)
    return;
  wm_screen_ctx = ctx;
  windows_head = NULL;
  windows_tail = NULL;
  focused_window = NULL;
  serial_print("[WM] Initialized with graphics context\n");
  wm_log_rect("[WM] Work area", wm_work_area());
}

static void wm_emit_focus_event(window_t *win) {
  focus_state_t state;
  if (win) {
    state.type = FOCUS_WINDOW;
    state.window = win;
    state.app = win->app;
  } else {
    state.type = FOCUS_DESKTOP;
    state.window = NULL;
    state.app = NULL;
  }
  ui_on_focus_changed(&state);
}

static bool wm_visible(const window_t *win) {
  return win->visible && !win->minimized;
}

/* What the window covers is drawn again in the next frame. Every change of
 * the window stack goes through here (and dock_damage, topbar_damage), so
 * clicks, opening and closing need no full frame. */
static void wm_damage_frame(const window_t *win) {
  if (win && wm_visible(win)) {
    rect_t r = win->maximized ? win->frame_rect : ui_shadow_bounds(win->frame_rect, &ui_shadow_window);
    kernel_damage(r.x, r.y, r.w, r.h);
    rect_t sheet = sheet_area(win);
    if (sheet.w) {
      sheet = ui_shadow_bounds(sheet, &ui_shadow_sheet);
      kernel_damage(sheet.x, sheet.y, sheet.w, sheet.h);
    }
  }
}

static window_t *wm_top_visible(void) {
  window_t *win = windows_tail;
  while (win && !wm_visible(win)) {
    win = win->prev;
  }
  return win;
}

static void wm_set_focus(window_t *win) {
  if (focused_window == win) {
    return;
  }
  if (focused_window) {
    menu_close_for_window(focused_window);
    focused_window->focused = false;
    wm_is_dragging = false;
    wm_resize_edges = 0;
    wm_damage_frame(focused_window);
  }
  focused_window = win;
  if (win) {
    win->focused = true;
    wm_damage_frame(win);
  }
  dock_damage();
  wm_emit_focus_event(win);
}

static rect_t wm_button(const window_t *win, int from_right) {
  return (rect_t){
      win->x + win->width - BTN_EDGE - BTN_SIZE - from_right * BTN_PACE,
      win->y + (UI_BAR_HEIGHT - BTN_SIZE) / 2, BTN_SIZE, BTN_SIZE};
}

/* Helper to unlink a window safely */
static void wm_unlink(window_t *win) {
  if (!win)
    return;

  if (win->prev) {
    win->prev->next = win->next;
  } else if (windows_head == win) {
    windows_head = win->next;
  }

  if (win->next) {
    win->next->prev = win->prev;
  } else if (windows_tail == win) {
    windows_tail = win->prev;
  }

  win->prev = NULL;
  win->next = NULL;
}

static bool wm_contains(window_t *win) {
  window_t *current = windows_head;

  while (current) {
    if (current == win) {
      return true;
    }
    current = current->next;
  }

  return false;
}

/* Helper to append to tail (top of Z-order) */
static void wm_append(window_t *win) {
  if (!win)
    return;

  if (wm_contains(win)) {
    wm_unlink(win);
  } else {
    win->prev = NULL;
    win->next = NULL;
  }

  if (!windows_tail) {
    windows_head = win;
    windows_tail = win;
    win->prev = NULL;
    win->next = NULL;
  } else {
    windows_tail->next = win;
    win->prev = windows_tail;
    win->next = NULL;
    windows_tail = win;
  }
}

rect_t wm_work_area(void) {
  int width = (int)(vbe_get_width() / ui_scale);
  int height = (int)(vbe_get_height() / ui_scale);

  return (rect_t){0, 0, width, height - DOCK_HEIGHT};
}

/* Inside the area where the window fits; one larger than the area keeps
 * its top left corner in it, so its title bar can be reached. */
static void wm_clamp_to(window_t *win, const rect_t *area, int x, int y) {
  if (x + win->width > area->x + area->w) {
    x = area->x + area->w - win->width;
  }
  if (y + win->height > area->y + area->h) {
    y = area->y + area->h - win->height;
  }
  win->x = x < area->x ? area->x : x;
  win->y = y < area->y ? area->y : y;
}

static bool wm_corner_taken(const window_t *win) {
  for (window_t *other = windows_head; other; other = other->next) {
    int dx = other->x - win->x;
    int dy = other->y - win->y;

    if (other != win && other->visible && dx > -WM_CORNER_NEAR &&
        dx < WM_CORNER_NEAR && dy > -WM_CORNER_NEAR && dy < WM_CORNER_NEAR) {
      return true;
    }
  }
  return false;
}

/* The place the window asked for, moved into the work area, then down and
 * right in steps while another window's corner is there. If every step is
 * taken the window stays at the first one. */
static void wm_place_window(window_t *win) {
  rect_t area = wm_work_area();
  int want_x = win->x;
  int want_y = win->y;

  for (int step = 0; step < WM_CASCADE_TRIES; ++step) {
    wm_clamp_to(win, &area, want_x + step * WM_CASCADE_STEP,
                want_y + step * WM_CASCADE_STEP);
    if (!wm_corner_taken(win)) {
      break;
    }
    if (step == WM_CASCADE_TRIES - 1) {
      wm_clamp_to(win, &area, want_x, want_y);
    }
  }
  window_update_rects(win);
  wm_log_rect("[WM] Placed", win->frame_rect);
}

void wm_add_window(window_t *win) {
  if (!win || !wm_screen_ctx)
    return;

  win->ctx = *wm_screen_ctx;
  wm_place_window(win);
  win->minimized = false;
  win->maximized = false;

  wm_append(win);
  wm_damage_frame(win);

  if (!(win->flags & WINDOW_FLAG_NO_DOCK)) {
    dock_register_window(win);
  }

  wm_focus_window(win);
}

void wm_remove_window(window_t *win) {
  if (!win)
    return;

  menu_close_for_window(win);
  if (wm_press_window == win) {
    wm_press_window = NULL;
  }
  sheet_close(win);
  wm_damage_frame(win);
  wm_unlink(win);
  if (focused_window == win) {
    wm_set_focus(wm_top_visible());
  }

  if (!(win->flags & WINDOW_FLAG_NO_DOCK)) {
    if (hover_window == win) {
      hover_window = NULL;
      hover_control = -1;
      hover_client = (rect_t){0};
    }
    dock_unregister_window(win);
  }

  if (win->app && win->app->close) {
    win->app->close(win);
  }
}

void wm_focus_window(window_t *win) {
  if (!win || !wm_visible(win))
    return;

  if (focused_window == win && windows_tail == win)
    return;

  if (windows_tail != win) {
    wm_append(win);
    wm_damage_frame(win);
  }
  wm_set_focus(win);
}

void wm_restore_window(window_t *win) {
  if (!win) {
    return;
  }
  win->minimized = false;
  win->visible = true;
  wm_damage_frame(win);
  dock_damage();
  wm_focus_window(win);
}

static void damage_control(const window_t *win, int control) {
  if (!win || control < 0) return;
  rect_t r = wm_button(win, control);
  kernel_damage(r.x, r.y, r.w, r.h);
}

void wm_minimize_window(window_t *win) {
  if (!win || !wm_visible(win)) return;
  serial_print("[WM] Minimize (Hide)\n");
  wm_damage_frame(win);
  win->minimized = true;
  win->visible = false;
  if (win == focused_window) wm_set_focus(wm_top_visible());
  else dock_damage();
}

window_t *wm_get_focused_window(void) { return focused_window; }

/* The window gets a new frame: what it covered and what it covers now are
 * drawn again, and its app learns about a new size. */
static void wm_set_frame(window_t *win, rect_t frame) {
  bool resized = frame.w != win->width || frame.h != win->height;

  if (!resized && frame.x == win->x && frame.y == win->y) {
    return;
  }
  wm_damage_frame(win);
  win->x = frame.x;
  win->y = frame.y;
  win->width = frame.w;
  win->height = frame.h;
  window_update_rects(win);
  wm_damage_frame(win);
  if (resized && win->app && win->app->handle_event) {
    event_t event = {.type = EVENT_WINDOW_RESIZE};
    win->app->handle_event(win, &event);
  }
}

static bool wm_resizable(const window_t *win) {
  return !(win->flags & WINDOW_FLAG_NO_RESIZE) && !win->maximized;
}

/* The edges of the window at (x, y), WM_EDGE_* */
static int wm_edges_at(const window_t *win, int x, int y) {
  rect_t frame = win->frame_rect;
  int right = frame.x + frame.w;
  int bottom = frame.y + frame.h;
  int edges = 0;

  if (x < frame.x - WM_RESIZE_OUTSIDE || x >= right + WM_RESIZE_OUTSIDE ||
      y < frame.y - WM_RESIZE_OUTSIDE || y >= bottom + WM_RESIZE_OUTSIDE) {
    return 0;
  }
  if (x < frame.x + WM_RESIZE_INSIDE) {
    edges |= WM_EDGE_LEFT;
  } else if (x >= right - WM_RESIZE_INSIDE) {
    edges |= WM_EDGE_RIGHT;
  }
  if (y < frame.y + WM_RESIZE_INSIDE) {
    edges |= WM_EDGE_TOP;
  } else if (y >= bottom - WM_RESIZE_INSIDE) {
    edges |= WM_EDGE_BOTTOM;
  }
  if (edges & (WM_EDGE_LEFT | WM_EDGE_RIGHT)) {
    if (y < frame.y + WM_RESIZE_CORNER) {
      edges |= WM_EDGE_TOP;
    } else if (y >= bottom - WM_RESIZE_CORNER) {
      edges |= WM_EDGE_BOTTOM;
    }
  }
  if (edges & (WM_EDGE_TOP | WM_EDGE_BOTTOM)) {
    if (x < frame.x + WM_RESIZE_CORNER) {
      edges |= WM_EDGE_LEFT;
    } else if (x >= right - WM_RESIZE_CORNER) {
      edges |= WM_EDGE_RIGHT;
    }
  }
  return edges;
}

/* The window whose edge or corner is at (x, y) in the work area, front to
 * back: a window takes every point of its frame, so an edge never reaches
 * through the window in front. */
static window_t *wm_resize_target(int x, int y, int *edges) {
  rect_t area = wm_work_area();

  if (!rect_contains(&area, x, y)) {
    return NULL;
  }
  for (window_t *win = windows_tail; win; win = win->prev) {
    int found;

    if (!wm_visible(win)) {
      continue;
    }
    rect_t sheet = sheet_area(win);
    if (rect_contains(&sheet, x, y)) return NULL;
    found = wm_resizable(win) ? wm_edges_at(win, x, y) : 0;
    if (found) {
      *edges = found;
      return win;
    }
    if (rect_contains(&win->frame_rect, x, y)) {
      return NULL;
    }
  }
  return NULL;
}

static cursor_shape_t wm_edges_shape(int edges) {
  bool across = (edges & (WM_EDGE_LEFT | WM_EDGE_RIGHT)) != 0;
  bool along = (edges & (WM_EDGE_TOP | WM_EDGE_BOTTOM)) != 0;

  if (across && along) {
    return ((edges & WM_EDGE_LEFT) != 0) == ((edges & WM_EDGE_TOP) != 0)
               ? CURSOR_RESIZE_NWSE
               : CURSOR_RESIZE_NESW;
  }
  return across ? CURSOR_RESIZE_H : along ? CURSOR_RESIZE_V : CURSOR_ARROW;
}

cursor_shape_t wm_pointer_shape(int x, int y) {
  int edges = 0;

  if (wm_resize_edges) {
    return wm_edges_shape(wm_resize_edges);
  }
  if (wm_is_dragging || wm_press_window || !wm_resize_target(x, y, &edges)) {
    return CURSOR_ARROW;
  }
  return wm_edges_shape(edges);
}

bool wm_grabs_pointer(void) {
  return (wm_is_dragging || wm_resize_edges) && focused_window;
}

static int wm_clamp(int value, int low, int high) {
  return value < low ? low : (value > high ? high : value);
}

/* The dragged edges follow the pointer, which stays in the work area. The
 * frame keeps its minimum size and is never larger than the work area. */
static void wm_resize_to(window_t *win, int mx, int my) {
  rect_t area = wm_work_area();
  rect_t from = wm_resize_from;
  int min_w = win->min_width > 0 ? win->min_width : WM_MIN_WIDTH;
  int min_h = win->min_height > 0 ? win->min_height : WM_MIN_HEIGHT;
  int left = from.x;
  int top = from.y;
  int right = from.x + from.w;
  int bottom = from.y + from.h;
  int dx = wm_clamp(mx, area.x, area.x + area.w - 1) - wm_resize_start_x;
  int dy = wm_clamp(my, area.y, area.y + area.h - 1) - wm_resize_start_y;

  if (wm_resize_edges & WM_EDGE_LEFT) {
    left = wm_clamp(from.x + dx, right - area.w, right - min_w);
  } else if (wm_resize_edges & WM_EDGE_RIGHT) {
    right = wm_clamp(right + dx, left + min_w, left + area.w);
  }
  if (wm_resize_edges & WM_EDGE_TOP) {
    top = wm_clamp(from.y + dy, area.y, bottom - min_h);
    top = top < bottom - area.h ? bottom - area.h : top;
  } else if (wm_resize_edges & WM_EDGE_BOTTOM) {
    bottom = wm_clamp(bottom + dy, top + min_h, top + area.h);
  }
  wm_set_frame(win, (rect_t){left, top, right - left, bottom - top});
}

/* ===========================================================================
 * Rendering
 * =========================================================================*/

static bool wm_has_actions(const window_t *win) {
  return win->show_actions || (win->app && win->app->menu);
}

static int wm_control_count(const window_t *win) {
  if (setup_mode()) return 0; /* the installer stays until it is done */
  return ((win->flags & WINDOW_FLAG_NO_RESIZE) ? 2 : 3) + (wm_has_actions(win) ? 1 : 0);
}

static int wm_control_state(const window_t *win, int i) {
  return hover_window == win && hover_control == i ? 1 : 0;
}

/* The buttons: quiet until the pointer is over them */
static void wm_render_buttons(window_t *win) {
  gfx_context_t *ctx = &win->ctx;
  bool resizable = !(win->flags & WINDOW_FLAG_NO_RESIZE);
  for (int i = 0; i < wm_control_count(win); ++i) {
    rect_t r = wm_button(win, i);
    int state = wm_control_state(win, i);
    unsigned sign = i == 0 ? GEMOS_SIGN_CLOSE : i == 1 && resizable ? GEMOS_SIGN_MAX :
                    i == (resizable ? 2 : 1) ? GEMOS_SIGN_MIN : GEMOS_SIGN_DOWN;
    bool night = (win->flags & WINDOW_FLAG_NIGHT) != 0;
    uint32_t ink = night ? state ? UI_NIGHT_INK : UI_NIGHT_MUTED : state ? UI_INK : UI_MUTED;
    if (state) {
      ui_round_fill(ctx, r, BTN_SIZE / 2, i ? night ? UI_NIGHT_PICK : UI_BUTTON_HOVER : 0xdf4545);
      if (!i) ink = 0xffffff;
    }
    sign_draw(ctx, r.x + (BTN_SIZE - 17) / 2, r.y + (BTN_SIZE - 17) / 2, 17, sign, ink);
  }
}

static void wm_render_title(window_t *win) {
  gfx_context_t *ctx = &win->ctx;
  rect_t leftmost = wm_button(win, wm_control_count(win) - 1);
  bool night = (win->flags & WINDOW_FLAG_NIGHT) != 0;
  gfx_fill_rect(ctx, win->x, win->y, win->width, BORDER_W + TITLE_BAR_H, night ? UI_NIGHT : UI_PAPER);
  font_label(ctx, (rect_t){win->x + 20, win->y, leftmost.x - 8 - win->x - 20, UI_BAR_HEIGHT},
             win->title, UI_STRONG, night ? UI_NIGHT_MUTED : UI_MUTED, 0);
}

static void wm_render_window(window_t *win) {
  static ui_window_corners_t saved;
  rect_t frame = win->frame_rect;
  gfx_context_t *ctx = &win->ctx;
  bool unified = (win->flags & WINDOW_FLAG_UNIFIED) != 0;
  gfx_reset_clip(ctx);
  if (!win->maximized)
    ui_shadow(ctx, frame, UI_WINDOW_RADIUS, win->focused ? &ui_shadow_window : &ui_shadow_back);
  gfx_set_clip(ctx, frame.x, frame.y, frame.w, frame.h);
  if (!win->maximized) ui_window_capture(ctx, frame, &saved);
  if (!unified) wm_render_title(win);
  gfx_set_clip(ctx, win->client_rect.x, win->client_rect.y,
               win->client_rect.w, win->client_rect.h);
  if (win->app && win->app->render) {
    win->app->render(win);
  } else {
    gfx_fill_rect(ctx, win->client_rect.x, win->client_rect.y,
                  win->client_rect.w, win->client_rect.h, UI_PAPER);
  }
  gfx_set_clip(ctx, frame.x, frame.y, frame.w, frame.h);
  wm_render_buttons(win);
  if (!win->maximized) {
    uint32_t edge = win->flags & WINDOW_FLAG_NIGHT ? UI_NIGHT : UI_LINE;
    gfx_draw_rect(ctx, frame.x, frame.y, frame.w, frame.h, edge);
    ui_window_finish(ctx, frame, &saved, edge);
  } else {
    gfx_draw_rect(ctx, frame.x, frame.y, frame.w, frame.h, UI_PAPER);
  }
  gfx_reset_clip(ctx);
  sheet_render(win);
}

static bool wm_in_bound(const window_t *win) {
  rect_t r = win->maximized ? win->frame_rect : ui_shadow_bounds(win->frame_rect, &ui_shadow_window);
  rect_t area = {r.x * ui_scale, r.y * ui_scale, r.w * ui_scale, r.h * ui_scale};
  rect_t bound = wm_screen_ctx->bound_rect;
  rect_t out;

  rect_t sheet = sheet_area(win);
  if (sheet.w) {
    sheet = ui_shadow_bounds(sheet, &ui_shadow_sheet);
    sheet = (rect_t){sheet.x * ui_scale, sheet.y * ui_scale, sheet.w * ui_scale, sheet.h * ui_scale};
    if (rect_intersect(&sheet, &bound, &out)) return true;
  }
  return rect_intersect(&area, &bound, &out);
}

void wm_render_all(void) {
  /* Sync all window framebuffer pointers to the current screen context.
   * Required for BGA page flipping: screen_ctx.framebuffer alternates
   * between VRAM pages each frame, but win->ctx copies the pointer
   * by value at window creation time. Without this sync, windows
   * render to the wrong buffer and cause flickering. The bound (the part
   * of the frame drawn) is copied the same way. */
  window_t *sync = windows_head;
  while (sync) {
    sync->ctx.framebuffer = wm_screen_ctx->framebuffer;
    sync->ctx.bound_rect = wm_screen_ctx->bound_rect;
    gfx_reset_clip(&sync->ctx);
    sync = sync->next;
  }

  /* Render from Head (Bottom) to Tail (Top), only what the bound touches */
  window_t *curr = windows_head;
  while (curr) {
    if (wm_visible(curr) && wm_in_bound(curr)) {
      wm_render_window(curr);
    }
    curr = curr->next;
  }
}

void wm_damage_app_clients(const struct app *app) {
  for (window_t *win = windows_head; win; win = win->next) {
    if (win->app == app && wm_visible(win)) {
      rect_t client = win->client_rect;
      kernel_damage(client.x, client.y, client.w, client.h);
    }
  }
}

/* ===========================================================================
 * Event Handling
 * =========================================================================*/

/* Hit test in front-to-back order. Hidden windows remain in the dock. */
static window_t *wm_window_at(int x, int y) {
  for (window_t *win = windows_tail; win; win = win->prev) {
    rect_t sheet = sheet_area(win);
    if (wm_visible(win) && (rect_contains(&win->frame_rect, x, y) || rect_contains(&sheet, x, y))) {
      return win;
    }
  }
  return NULL;
}

static bool same_rect(rect_t a, rect_t b) {
  return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

bool wm_pressed(const window_t *win) { return win == wm_press_window; }

bool wm_client_hovered(const window_t *win, rect_t area) {
  return win == hover_window && same_rect(area, hover_client);
}

void wm_update_hover(int x, int y) {
  window_t *win = wm_window_at(x, y);
  int index = -1;
  rect_t client = {0};
  if (win && !sheet_area(win).w) {
    for (int i = 0; i < wm_control_count(win); ++i) {
      rect_t r = wm_button(win, i);
      if (rect_contains(&r, x, y)) { index = i; break; }
    }
    if (win->client_hover && rect_contains(&win->client_rect, x, y))
      client = win->client_hover(win, x, y);
  }
  if (win == hover_window && index == hover_control && same_rect(client, hover_client)) return;
  damage_control(hover_window, hover_control);
  if (hover_client.w) kernel_damage(hover_client.x, hover_client.y, hover_client.w, hover_client.h);
  hover_window = win;
  hover_control = index;
  hover_client = client;
  damage_control(hover_window, hover_control);
  if (hover_client.w) kernel_damage(hover_client.x, hover_client.y, hover_client.w, hover_client.h);
}

/* A maximized window fills the work area; it cannot be dragged or resized
 * until the button restores its old frame. */
static void wm_toggle_maximize(window_t *win) {
  rect_t frame = win->restore_rect;

  if (!win->maximized) {
    win->restore_rect = win->frame_rect;
    frame = wm_work_area();
  }
  win->maximized = !win->maximized;
  wm_set_frame(win, frame);
  wm_log_rect(win->maximized ? "[WM] Maximized" : "[WM] Restored",
              win->frame_rect);
}

static void wm_handle_click(event_t *event) {
  int x = event->data.mouse.x;
  int y = event->data.mouse.y;
  window_t *win = wm_window_at(x, y);

  int edges = 0;
  window_t *resized = wm_resize_target(x, y, &edges);

  wm_press_window = NULL;
  if (resized) {
    wm_focus_window(resized);
    wm_resize_edges = edges;
    wm_resize_start_x = x;
    wm_resize_start_y = y;
    wm_resize_from = resized->frame_rect;
    return;
  }
  if (!win) {
    wm_set_focus(NULL);
    return;
  }
  wm_focus_window(win);

  rect_t sheet = sheet_area(win);
  if (sheet.w) { /* a question waits: only it answers, and the bar moves */
    if (rect_contains(&sheet, x, y)) {
      wm_press_window = win;
      sheet_event(win, event);
    } else if (y < win->y + UI_BAR_HEIGHT) {
      wm_is_dragging = !win->maximized;
      wm_drag_offset_x = win->x - x;
      wm_drag_offset_y = win->y - y;
    }
    return;
  }

  rect_t close = wm_button(win, 0);
  if (rect_contains(&close, x, y)) {
    if (!win->app || !win->app->request_close || !win->app->request_close(win)) {
      serial_print("[WM] Close Window\n");
      wm_remove_window(win);
    }
    return;
  }
  bool resizable = !(win->flags & WINDOW_FLAG_NO_RESIZE);
  if (resizable) {
    rect_t max = wm_button(win, 1);
    if (rect_contains(&max, x, y)) {
      wm_toggle_maximize(win);
      return;
    }
  }
  rect_t min = wm_button(win, resizable ? 2 : 1);
  if (rect_contains(&min, x, y)) {
    wm_minimize_window(win);
    return;
  }
  if (wm_has_actions(win)) {
    rect_t more = wm_button(win, wm_control_count(win) - 1);
    if (rect_contains(&more, x, y)) {
      if (win->show_actions) win->show_actions(win, more.x, more.y + more.h);
      else shell_open_window_menu(win->app->menu, more.x, more.y + more.h);
      return;
    }
  }

  rect_t title = {win->x, win->y, win->width, BORDER_W + TITLE_BAR_H};
  bool control = (win->flags & WINDOW_FLAG_UNIFIED) && win->bar_control &&
                 win->bar_control(win, x, y);
  if (!control && rect_contains(&title, x, y)) {
    wm_is_dragging = !win->maximized;
    wm_drag_offset_x = win->x - x;
    wm_drag_offset_y = win->y - y;
  } else if (rect_contains(&win->client_rect, x, y) && win->app &&
             win->app->handle_event) {
    wm_press_window = win;
    win->app->handle_event(win, event);
  }
}

static void wm_handle_context_click(event_t *event) {
  int x = event->data.mouse.x;
  int y = event->data.mouse.y;
  rect_t area = wm_work_area();
  if (!rect_contains(&area, x, y)) {
    return;
  }
  window_t *win = wm_window_at(x, y);
  if (win && !sheet_area(win).w && win->app && win->app->handle_event &&
      rect_contains(&win->client_rect, x, y)) {
    if (focused_window != win) {
      wm_focus_window(win);
    }
    win->app->handle_event(win, event);
  }
}

void wm_handle_event(event_t *event) {
  if (!event)
    return;

  if (event->type == EVENT_MOUSE_CLICK) {
    if (event->data.mouse.button == MOUSE_BUTTON_LEFT) {
      wm_handle_click(event);
    } else if (event->data.mouse.button == MOUSE_BUTTON_RIGHT) {
      wm_handle_context_click(event);
    }
  } else if (event->type == EVENT_MOUSE_MOVE) {
    if (wm_resize_edges && focused_window) {
      wm_resize_to(focused_window, event->data.mouse.x, event->data.mouse.y);
    } else if (wm_is_dragging && focused_window) {
      int mx = event->data.mouse.x;
      int my = event->data.mouse.y;

      rect_t area = wm_work_area();
      wm_damage_frame(focused_window);
      int x = mx + wm_drag_offset_x;
      int y = my + wm_drag_offset_y;
      /* the title bar stays where it can be grabbed again: below the
       * topbar, above the dock, partly on screen */
      int min_x = area.x + WM_KEEP_VISIBLE - focused_window->width;
      int max_x = area.x + area.w - WM_KEEP_VISIBLE;
      int max_y = area.y + area.h - (BORDER_W + TITLE_BAR_H);

      focused_window->x = x < min_x ? min_x : (x > max_x ? max_x : x);
      focused_window->y = y < area.y ? area.y : (y > max_y ? max_y : y);

      window_update_rects(focused_window);
      wm_damage_frame(focused_window);
    } else {
      window_t *win = wm_press_window ? wm_press_window : focused_window;
      if (win && sheet_area(win).w) sheet_event(win, event);
      else if (win && wm_visible(win) && win->app && win->app->handle_event) {
        win->app->handle_event(win, event);
      }
    }
  } else if (event->type == EVENT_MOUSE_RELEASE) {
    window_t *pressed = wm_press_window;

    if (wm_is_dragging && focused_window) {
      wm_log_rect("[WM] Dropped", focused_window->frame_rect);
    }
    if (wm_resize_edges && focused_window) {
      wm_log_rect("[WM] Resized", focused_window->frame_rect);
    }
    wm_is_dragging = false;
    wm_resize_edges = 0;
    wm_press_window = NULL;
    if (pressed && sheet_area(pressed).w) sheet_event(pressed, event);
    else if (pressed && pressed->app && pressed->app->handle_event) {
      pressed->app->handle_event(pressed, event);
    }
  } else if (event->type == EVENT_KEY_PRESS ||
             event->type == EVENT_KEY_RELEASE) {
    if (focused_window && sheet_area(focused_window).w) {
      sheet_event(focused_window, event);
    } else if (focused_window) {
      if (focused_window->app && focused_window->app->handle_event) {
        focused_window->app->handle_event(focused_window, event);
      }
    }
  }
}
