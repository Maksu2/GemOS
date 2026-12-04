#include "dock.h"

#include "../../../drivers/serial.h"
#include "../../../drivers/vbe.h"
#include "../../app/app.h"
#include "../../gfx/font/font.h"
#include "../../gui/topbar/topbar.h"
#include "../../gui/wm/wm.h"
#include "../../include/gui_loop.h"
#include "../round.h"
#include "../theme.h"
#include "../ui_scale.h"
#include <gemos/console_abi.h>
#include <gemos/utf8.h>
#include <string.h>

#define GAP 3
#define PIN_WIDTH 40
#define WINDOW_MIN 38
#define WINDOW_MAX 150
#define ARROW_WIDTH 22
#define MAX_ITEMS (MAX_DOCK_ITEMS + SHELL_PIN_COUNT)

typedef struct {
  window_t *window;
  const icon_t *icon;
  int pin;
  rect_t area;
  char label[32];
} button_t;

static window_t *windows[MAX_DOCK_ITEMS];
static button_t buttons[MAX_ITEMS];
static int count, button_count, offset, visible;
static bool arrows, layout_dirty;
static int hover = -1;

static rect_t bar_area(void) {
  return (rect_t){0, (int)(vbe_get_height() / ui_scale) - DOCK_HEIGHT,
                  (int)(vbe_get_width() / ui_scale), DOCK_HEIGHT};
}

static const icon_t *window_icon(const window_t *window) {
  if (window->icon) return window->icon;
  if (window->app && window->app->icon) return window->app->icon;
  return &icon_missing;
}

static int window_pin(const window_t *window) {
  const char *title = window->title;
  /* The hosted Terminal title predates the shorter Start label. */
  if (!strcmp(title, "GemOS Terminal")) title += sizeof("GemOS ") - 1U;
  for (unsigned pin = 0; pin < SHELL_PIN_COUNT; ++pin) {
    const char *label = shell_pin_label(pin);
    size_t n = strlen(label);
    if (!strncmp(title, label, n) && (!title[n] || title[n] == ' ' || title[n] == ':'))
      return (int)pin;
  }
  return -1;
}

static void add_window(window_t *window) {
  buttons[button_count++] = (button_t){.window = window, .icon = window_icon(window), .pin = -1};
}

static void set_title(button_t *button, int width) {
  if (!button->window || width < 76) return;
  const char *title = button->window->title;
  size_t end = gemos_utf8_prefix(title, strlen(title), sizeof(button->label) - 4U);
  if (end == strlen(title) && font_text_width(title, 13) <= width - 36) {
    strcpy(button->label, title);
    return;
  }
  do {
    memcpy(button->label, title, end);
    strcpy(button->label + end, "...");
    if (font_text_width(button->label, 13) <= width - 36) return;
    end = gemos_utf8_prev(title, end);
  } while (end);
  strcpy(button->label, "...");
}

static void arrange(void) {
  layout_dirty = false;
  rect_t bar = bar_area();
  int available = bar.w - SHELL_TASKS_LEFT - SHELL_TRAY_WIDTH;
  int pins = 0;
  bool have_pin[SHELL_PIN_COUNT] = {false};
  int groups[MAX_DOCK_ITEMS];
  for (int i = 0; i < count; ++i) {
    groups[i] = window_pin(windows[i]);
    if (groups[i] >= 0) have_pin[groups[i]] = true;
  }
  for (unsigned p = 0; p < SHELL_PIN_COUNT; ++p)
    pins += !have_pin[p] && shell_pin_available(p);
  /* Keep the most useful pins when space is scarce. All pinned apps
   * remain available from the launcher. */
  int keep = pins;
  while (keep > 0 && keep * (PIN_WIDTH + GAP) + count * (WINDOW_MIN + GAP) - GAP > available)
    --keep;

  button_count = 0;
  pins = 0;
  for (unsigned p = 0; p < SHELL_PIN_COUNT; ++p) {
    if (!have_pin[p] && shell_pin_available(p) && pins < keep) {
      buttons[button_count++] = (button_t){.pin = (int)p, .icon = shell_pin_icon(p)};
      ++pins;
    }
    for (int i = 0; i < count; ++i)
      if (groups[i] == (int)p) add_window(windows[i]);
  }
  for (int i = 0; i < count; ++i) if (groups[i] < 0) add_window(windows[i]);

  int x = SHELL_TASKS_LEFT;
  arrows = count * (WINDOW_MIN + GAP) - GAP > available;
  visible = button_count;
  int width = count ? (available - pins * PIN_WIDTH - (button_count - 1) * GAP) / count : 0;
  if (arrows) {
    x += ARROW_WIDTH + GAP;
    visible = (available - 2 * (ARROW_WIDTH + GAP) + GAP) / (WINDOW_MIN + GAP);
    if (visible < 1) visible = 1;
    if (offset > button_count - visible) offset = button_count - visible;
    width = WINDOW_MIN;
  } else {
    offset = 0;
  }
  if (width > WINDOW_MAX) width = WINDOW_MAX;
  for (int i = offset; i < offset + visible; ++i) {
    button_t *button = &buttons[i];
    int w = button->window ? width : PIN_WIDTH;
    button->area = (rect_t){x, bar.y + 4, w, 36};
    set_title(button, w);
    x += w + GAP;
  }
  hover = -1;
}

void dock_init(void) { layout_dirty = true; }

void dock_damage(void) {
  layout_dirty = true;
  rect_t bar = bar_area();
  kernel_damage(SHELL_TASKS_LEFT, bar.y, bar.w - SHELL_TASKS_LEFT - SHELL_TRAY_WIDTH, bar.h);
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

static rect_t arrow(rect_t bar, bool right) {
  return (rect_t){right ? bar.w - SHELL_TRAY_WIDTH - ARROW_WIDTH : SHELL_TASKS_LEFT,
                  bar.y + 4, ARROW_WIDTH, 36};
}

void dock_render(gfx_context_t *ctx) {
  rect_t bar = bar_area();
  if (ctx->clip_rect.y + ctx->clip_rect.h <= bar.y * ui_scale) return;
  if (layout_dirty) arrange();
  gfx_fill_rect(ctx, bar.x, bar.y, bar.w, bar.h, UI_BAR);
  for (int i = offset; i < offset + visible; ++i) {
    button_t *button = &buttons[i];
    rect_t r = button->area, clip;
    rect_t physical = {r.x * ui_scale, r.y * ui_scale, r.w * ui_scale, r.h * ui_scale};
    if (!rect_intersect(&physical, &ctx->clip_rect, &clip)) continue;
    const window_t *win = button->window;
    if (win || i == hover) ui_round_fill(ctx, r, 8, i == hover || (win && win->focused) ?
                                        UI_BAR_HI : UI_BAR_BUTTON);
    int middle = r.x + r.w / 2;
    int x = button->label[0] ? r.x + 8 : middle - 10;
    icon_draw_ui(ctx, x, r.y + 7, button->icon, UI_BAR_INK, 20);
    if (button->label[0]) font_draw_text(ctx, r.x + 34, r.y + 9, button->label, 13, UI_BAR_INK);
    if (win && !win->minimized) {
      int width = win->focused ? 20 : 8;
      gfx_fill_rect(ctx, middle - width / 2, r.y + r.h - 5, width, 3,
                    win->focused ? UI_ACCENT_DARK : 0x9AA0A8);
    }
  }
  if (arrows) {
    rect_t left = arrow(bar, false), right = arrow(bar, true);
    font_draw_text(ctx, left.x + 7, left.y + 9, "<", 15, offset ? UI_BAR_INK : UI_BAR_MUTED);
    font_draw_text(ctx, right.x + 7, right.y + 9, ">", 15,
                   offset + visible < button_count ? UI_BAR_INK : UI_BAR_MUTED);
  }
}

static void damage_button(int i) {
  if (i < 0) return;
  rect_t r = buttons[i].area;
  kernel_damage(r.x, r.y, r.w, r.h);
}

static void scroll_tasks(int direction) {
  int next = offset + direction;
  if (next >= 0 && next + visible <= button_count) {
    offset = next;
    dock_damage();
  }
}

bool dock_handle_event(event_t *event) {
  if (layout_dirty) arrange();
  if (event->type == EVENT_KEY_PRESS && (event->data.key.modifiers & GEMOS_KEYMOD_ALT)) {
    uint32_t key = event->data.key.character;
    if (arrows && (key == GEMOS_KEY_LEFT || key == GEMOS_KEY_RIGHT)) {
      scroll_tasks(key == GEMOS_KEY_LEFT ? -1 : 1);
      return true;
    }
  }
  if (event->type != EVENT_MOUSE_MOVE && event->type != EVENT_MOUSE_CLICK) return false;
  rect_t bar = bar_area();
  int x = event->data.mouse.x;
  int y = event->data.mouse.y;
  int hit = -1;
  for (int i = offset; i < offset + visible; ++i) {
    if (rect_contains(&buttons[i].area, x, y)) { hit = i; break; }
  }
  if (event->type == EVENT_MOUSE_MOVE) {
    if (hover != hit) {
      damage_button(hover);
      hover = hit;
      damage_button(hover);
    }
    return rect_contains(&bar, x, y);
  }
  if (!rect_contains(&bar, x, y)) return false;
  if (hit >= 0) {
    button_t *button = &buttons[hit];
    if (!button->window) shell_open_pin((unsigned)button->pin);
    else if (button->window->focused) wm_minimize_window(button->window);
    else wm_restore_window(button->window);
  } else if (arrows) {
    rect_t left = arrow(bar, false), right = arrow(bar, true);
    if (rect_contains(&left, x, y)) scroll_tasks(-1);
    else if (rect_contains(&right, x, y)) scroll_tasks(1);
  }
  return true;
}
