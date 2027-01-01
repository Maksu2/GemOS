#include "dock.h"

#include "../../../drivers/serial.h"
#include "../../../drivers/vbe.h"
#include "../../app/app.h"
#include "../../gui/topbar/topbar.h"
#include "../../gui/wm/wm.h"
#include "../../include/gui_loop.h"
#include "../../setup/setup.h"
#include "../kit.h"
#include "../ui_scale.h"

/* The dock: the gem that opens Start, the programs always at hand, then
 * those running besides. A program with several windows has one place;
 * clicks go through its windows. */
#define ITEM 38
#define GAP 10
#define PAD 11
#define HEIGHT (ITEM + 16)
#define MAX_ITEMS (1 + SHELL_PIN_COUNT + MAX_DOCK_ITEMS)

typedef struct {
  const icon_t *icon;
  int pin; /* -1: not one of the programs at hand */
} item_t;

static window_t *windows[MAX_DOCK_ITEMS];
static item_t items[MAX_ITEMS];
static int count, item_count;
static int hover = -1;

static const icon_t *window_icon(const window_t *window) {
  if (window->icon) return window->icon;
  if (window->app && window->app->icon) return window->app->icon;
  return &icon_missing;
}

static void arrange(void) {
  item_count = 0;
  items[item_count++] = (item_t){&icon_system, -1};
  for (unsigned p = 0; p < SHELL_PIN_COUNT; ++p)
    if (shell_pin_available(p)) items[item_count++] = (item_t){shell_pin_icon(p), (int)p};
  int room = ((int)(vbe_get_width() / ui_scale) - 2 * PAD - 200 + GAP) / (ITEM + GAP);
  for (int i = 0; i < count && item_count < room; ++i) {
    const icon_t *icon = window_icon(windows[i]);
    int at = 1;
    while (at < item_count && items[at].icon->sign != icon->sign) ++at;
    if (at == item_count) items[item_count++] = (item_t){icon, -1};
  }
}

static rect_t bar_area(void) {
  int w = item_count * (ITEM + GAP) - GAP + 2 * PAD;
  return (rect_t){((int)(vbe_get_width() / ui_scale) - w) / 2,
                  (int)(vbe_get_height() / ui_scale) - 6 - HEIGHT, w, HEIGHT};
}

static rect_t item_area(rect_t bar, int i) {
  return (rect_t){bar.x + PAD + i * (ITEM + GAP) - 4, bar.y + 4, ITEM + 8, HEIGHT - 8};
}

void dock_init(void) { arrange(); }

static void damage_bar(void) {
  rect_t r = ui_shadow_bounds(bar_area(), &ui_shadow_dock);
  kernel_damage(r.x, r.y, r.w, r.h);
}

void dock_damage(void) {
  int before = item_count;
  rect_t was = ui_shadow_bounds(bar_area(), &ui_shadow_dock);
  arrange();
  if (item_count != before) {
    kernel_damage(was.x, was.y, was.w, was.h);
    hover = -1;
  }
  damage_bar();
}

void dock_register_window(window_t *win) {
  if (!win || count >= MAX_DOCK_ITEMS) return;
  for (int i = 0; i < count; ++i) if (windows[i] == win) return;
  windows[count++] = win;
  dock_damage();
  serial_print("[DOCK] Window Registered\n");
}

void dock_unregister_window(window_t *win) {
  for (int i = 0; i < count; ++i) {
    if (windows[i] != win) continue;
    for (int j = i + 1; j < count; ++j) windows[j - 1] = windows[j];
    windows[--count] = NULL;
    dock_damage();
    serial_print("[DOCK] Window Unregistered\n");
    return;
  }
}

static bool belongs(const window_t *win, int item) {
  return item > 0 && window_icon(win)->sign == items[item].icon->sign;
}

void dock_render(gfx_context_t *ctx) {
  if (setup_mode()) return;
  rect_t bar = bar_area(), all = ui_shadow_bounds(bar, &ui_shadow_dock);
  if (ctx->clip_rect.y + ctx->clip_rect.h <= all.y * ui_scale) return;
  ui_shadow(ctx, bar, UI_DOCK_RADIUS, &ui_shadow_dock);
  ui_round_fill(ctx, bar, UI_DOCK_RADIUS, UI_DOCK);
  ui_round_ring(ctx, bar, UI_DOCK_RADIUS, 1, UI_LINE);
  for (int i = 0; i < item_count; ++i) {
    rect_t r = item_area(bar, i);
    bool runs = false, acts = false;
    for (int n = 0; n < count; ++n) {
      if (!belongs(windows[n], i)) continue;
      runs = true;
      acts = acts || windows[n]->focused;
    }
    if (i == hover || (!i && shell_is_open())) ui_round_fill(ctx, r, 12, UI_HOVER);
    icon_draw(ctx, r.x + 7, r.y + 6, ITEM - 6, items[i].icon);
    if (runs) {
      int w = acts ? 12 : 4;
      ui_round_fill(ctx, (rect_t){r.x + (r.w - w) / 2, bar.y + HEIGHT - 6, w, 4}, 2,
                    acts ? UI_ACCENT : UI_MUTED);
    }
  }
}

static void damage_item(int i) {
  if (i < 0 || i >= item_count) return;
  rect_t r = item_area(bar_area(), i);
  kernel_damage(r.x, r.y, r.w, r.h);
}

void dock_damage_start(void) { damage_item(0); }

static void activate(int item) {
  if (!item) { shell_toggle(); return; }
  window_t *front = NULL, *next = NULL;
  int focused = -1;
  for (int i = 0; i < count; ++i)
    if (belongs(windows[i], item) && windows[i]->focused) focused = i;
  for (int i = 1; i <= count; ++i) { /* after the one in front, around */
    window_t *win = windows[(focused + i + count) % count];
    if (belongs(win, item) && !win->focused) { next = win; break; }
  }
  if (focused >= 0) front = windows[focused];
  shell_close();
  if (next) wm_restore_window(next);
  else if (front) wm_minimize_window(front);
  else if (items[item].pin >= 0) shell_open_pin((unsigned)items[item].pin);
}

bool dock_handle_event(event_t *event) {
  if (setup_mode()) return false;
  if (event->type != EVENT_MOUSE_MOVE && event->type != EVENT_MOUSE_CLICK) return false;
  rect_t bar = bar_area();
  int x = event->data.mouse.x, y = event->data.mouse.y, hit = -1;
  for (int i = 0; i < item_count; ++i) {
    rect_t r = item_area(bar, i);
    if (rect_contains(&r, x, y)) { hit = i; break; }
  }
  if (event->type == EVENT_MOUSE_MOVE) {
    if (hover != hit) {
      damage_item(hover);
      hover = hit;
      damage_item(hover);
    }
    return rect_contains(&bar, x, y);
  }
  if (!rect_contains(&bar, x, y)) return false;
  if (hit >= 0) activate(hit);
  return true;
}
