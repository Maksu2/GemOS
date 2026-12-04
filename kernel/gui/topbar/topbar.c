#include "topbar.h"

#include "../../../drivers/rtc.h"
#include "../../../drivers/serial.h"
#include "../../../drivers/usb.h"
#include "../../../drivers/vbe.h"
#include "../../app/app_manager.h"
#include "../../fs/disk_work.h"
#include "../../fs/gemfs.h"
#include "../../gfx/font/font.h"
#include "../../include/gui_loop.h"
#include "../../syscall.h"
#include "../../ui/dock/dock.h"
#include "../../ui/round.h"
#include "../../ui/theme.h"
#include "../../ui/ui_scale.h"
#include "../wm/wm.h"
#include <gemos/console_abi.h>
#include <gemos/utf8.h>
#include <string.h>

#define START_WIDTH 420
#define START_HEIGHT 444
#define PAGE_TILES 12
#define RECENT_CAPACITY 6
#define INSTALLED_CAPACITY 8
#define CHOICE_CAPACITY 32

typedef struct {
  const char *label, *name;
  const icon_t *icon;
} builtin_t;

static const builtin_t builtins[] = {
    {"Files", "Files", &icon_folder},
    {"Terminal", "User Terminal", &icon_terminal},
    {"Text Editor", "Text Editor", &icon_textedit},
    {"Rich Text", NULL, &icon_textfile},
    {"Paint", "Paint", &icon_paint},
    {"Photos", "Photos", &icon_generic_file},
    {"Task Manager", "Task Manager", &icon_system},
    {"Versions", "Version Manager", &icon_versions},
    {"Settings", NULL, &icon_system},
    {"Hardware", "Hardware Info", &icon_disk},
    {"Log Viewer", "Log Viewer", &icon_generic_file},
    {"About", "About GemOS", &icon_about},
};

typedef struct {
  char label[32];
  menu_action_t action;
} installed_t;

enum { RICH_TEXT = 3, SETTINGS = 8, FIRST_INSTALLED = 12, FIRST_SYSTEM = 20,
       FIRST_RECENT = 22, CHOICE_ALL = 28, CHOICE_MORE = 29,
       CHOICE_RESTART = 30, CHOICE_SHUTDOWN = 31 };
static installed_t installed[INSTALLED_CAPACITY], system_items[2];
static unsigned installed_count, system_count;
static int rich_text = -1;
static menu_t *settings, *restart;
static char recent[RECENT_CAPACITY][GEMFS_PATH_MAX];
static unsigned recent_count;
static char query[48];
static unsigned query_length;
static int hover = -1, focused = -1;
static int choices[CHOICE_CAPACITY], choice_count, page;
static bool open, all, more;
static rtc_date_t clock_value;
static bool clock_valid, usb_attached;

static int bar_top(void) { return (int)(vbe_get_height() / ui_scale) - DOCK_HEIGHT; }

static rect_t start_button(void) { return (rect_t){4, bar_top() + 4, 44, 36}; }

static rect_t tray(void) {
  return (rect_t){(int)(vbe_get_width() / ui_scale) - SHELL_TRAY_WIDTH,
                  bar_top(), SHELL_TRAY_WIDTH, DOCK_HEIGHT};
}

static rect_t panel(void) {
  return (rect_t){6, bar_top() - START_HEIGHT - 8, START_WIDTH, START_HEIGHT};
}

static void invalidate(rect_t r) { kernel_damage(r.x, r.y, r.w, r.h); }

static void gem(gfx_context_t *ctx, int x, int y, uint32_t color) {
  gfx_draw_line(ctx, x + 5, y + 3, x + 15, y + 3, color);
  gfx_draw_line(ctx, x + 5, y + 3, x + 1, y + 8, color);
  gfx_draw_line(ctx, x + 15, y + 3, x + 19, y + 8, color);
  gfx_draw_line(ctx, x + 1, y + 8, x + 19, y + 8, color);
  gfx_draw_line(ctx, x + 1, y + 8, x + 10, y + 18, color);
  gfx_draw_line(ctx, x + 19, y + 8, x + 10, y + 18, color);
  gfx_draw_line(ctx, x + 8, y + 3, x + 6, y + 8, color);
  gfx_draw_line(ctx, x + 12, y + 3, x + 14, y + 8, color);
  gfx_draw_line(ctx, x + 6, y + 8, x + 10, y + 18, color);
  gfx_draw_line(ctx, x + 14, y + 8, x + 10, y + 18, color);
}

static const char *name_of_path(const char *path) {
  const char *leaf = strrchr(path, '/');
  return leaf ? leaf + 1 : path;
}

static const char *label(int id) {
  if (id < FIRST_INSTALLED) return builtins[id].label;
  if (id < FIRST_SYSTEM) return installed[id - FIRST_INSTALLED].label;
  if (id < FIRST_RECENT) return system_items[id - FIRST_SYSTEM].label;
  if (id < CHOICE_ALL) return name_of_path(recent[id - FIRST_RECENT]);
  return "";
}

static unsigned folded(unsigned c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static bool matches(const char *label_text) {
  if (!query_length) return true;
  for (; *label_text; ++label_text) {
    unsigned n = 0;
    while (n < query_length && label_text[n] &&
           folded((unsigned char)label_text[n]) == folded((unsigned char)query[n])) ++n;
    if (n == query_length) return true;
  }
  return false;
}

static void update_choices(void) {
  choice_count = 0;
  if (!more) {
    for (int id = 0; id < FIRST_INSTALLED; ++id) {
      if (matches(label(id))) choices[choice_count++] = id;
    }
    if (all || query_length) {
      for (unsigned i = 0; i < installed_count; ++i) {
        if ((int)i != rich_text && matches(installed[i].label))
          choices[choice_count++] = FIRST_INSTALLED + (int)i;
      }
    }
    for (unsigned i = 0; i < system_count; ++i) {
      if (matches(system_items[i].label)) choices[choice_count++] = FIRST_SYSTEM + (int)i;
    }
  }
  if (more || query_length) {
    for (unsigned i = 0; i < recent_count; ++i) {
      if (matches(recent[i])) choices[choice_count++] = FIRST_RECENT + (int)i;
    }
  }
  if (page * PAGE_TILES >= choice_count) page = 0;
}

static bool enabled(int id) { return id != RICH_TEXT || rich_text >= 0; }

static int tile_id(int slot) {
  int index = page * PAGE_TILES + slot;
  return index < choice_count ? choices[index] : -1;
}

static rect_t tile(rect_t p, int slot) {
  return (rect_t){p.x + 10 + (slot % 4) * 100, p.y + 84 + (slot / 4) * 66, 98, 64};
}

static rect_t option_rect(rect_t p, int id) {
  switch (id) {
  case CHOICE_ALL: return (rect_t){p.x + 321, p.y + 57, 84, 25};
  case CHOICE_MORE: return (rect_t){p.x + 333, p.y + 290, 72, 25};
  case CHOICE_RESTART: return (rect_t){p.x + 219, p.y + 400, 86, 36};
  case CHOICE_SHUTDOWN: return (rect_t){p.x + 307, p.y + 400, 104, 36};
  default: return (rect_t){p.x + 8, p.y + 318 + (id - FIRST_RECENT) * 31, 404, 30};
  }
}

static const icon_t *choice_icon(int id) {
  if (id < FIRST_INSTALLED) return builtins[id].icon;
  if (id < FIRST_SYSTEM) return &icon_package;
  if (id < FIRST_RECENT) return &icon_setup;
  return &icon_generic_file;
}

static void ghost(gfx_context_t *ctx, rect_t r, int id, const char *title, int size) {
  if (hover == id || focused == id) ui_round_fill(ctx, r, 7, UI_HOVER);
  font_draw_text_fit(ctx, r.x + 8, r.y + (r.h - size) / 2 - 1, title, size, UI_INK, r.w - 16);
}

static void draw_panel(gfx_context_t *ctx) {
  rect_t p = panel();
  if (ctx->clip_rect.y >= (p.y + p.h) * ui_scale ||
      ctx->clip_rect.y + ctx->clip_rect.h <= p.y * ui_scale) return;
  ui_round_fill(ctx, p, 12, UI_FRAME);
  ui_round_fill(ctx, (rect_t){p.x + 1, p.y + 1, p.w - 2, p.h - 2}, 11, UI_PANEL);
  rect_t search = {p.x + 16, p.y + 14, 388, 38};
  ui_round_fill(ctx, search, 19, UI_FRAME);
  ui_round_fill(ctx, (rect_t){search.x + 2, search.y + 2, search.w - 4, search.h - 4}, 17, COLOR_WHITE);
  gfx_draw_rect(ctx, search.x + 13, search.y + 11, 10, 10, UI_MUTED);
  gfx_draw_line(ctx, search.x + 22, search.y + 20, search.x + 27, search.y + 25, UI_MUTED);
  font_draw_text_fit(ctx, search.x + 39, search.y + 10,
                     query_length ? query : "Type to search apps and files", 14,
                     query_length ? UI_INK : UI_MUTED, search.w - 52);

  font_draw_text(ctx, p.x + 18, p.y + 62, query_length ? "Search results" :
                 more ? "Recent" : all ? "All apps" : "Pinned", 13, UI_INK);
  const char *all_label = !all && !more ? "All apps >" :
                          (page + 1) * PAGE_TILES < choice_count ? "Next >" : "Pinned";
  ghost(ctx, option_rect(p, CHOICE_ALL), CHOICE_ALL, all_label, 13);
  for (int slot = 0; slot < PAGE_TILES; ++slot) {
    int id = tile_id(slot);
    if (id < 0) break;
    rect_t r = tile(p, slot);
    if (hover == id || focused == id) ui_round_fill(ctx, r, 8, UI_HOVER);
    uint32_t color = enabled(id) ? UI_INK : UI_MUTED;
    icon_draw_outline(ctx, r.x + 41, r.y + 14, choice_icon(id), color);
    const char *name = label(id);
    int w = font_text_width(name, 13);
    int left = w < r.w - 8 ? (r.w - w) / 2 : 4;
    font_draw_text_fit(ctx, r.x + left, r.y + 35, name, 13, color, r.w - left - 4);
    if (!enabled(id)) font_draw_text(ctx, r.x + 18, r.y + 48, "Install first", 12, UI_MUTED);
  }

  if (!query_length && !more) {
    font_draw_text(ctx, p.x + 18, p.y + 296, "Recent", 13, UI_INK);
    if (recent_count > 2) ghost(ctx, option_rect(p, CHOICE_MORE), CHOICE_MORE, "More >", 13);
    if (!recent_count) font_draw_text(ctx, p.x + 18, p.y + 326, "No recent files", 13, UI_MUTED);
    for (unsigned i = 0; i < recent_count && i < 2; ++i) {
      int id = FIRST_RECENT + (int)i;
      rect_t r = option_rect(p, id);
      if (hover == id || focused == id) ui_round_fill(ctx, r, 7, UI_HOVER);
      icon_draw_outline(ctx, r.x + 10, r.y + 7, &icon_generic_file, UI_INK);
      font_draw_text_fit(ctx, r.x + 36, r.y + 6, label(id), 13, UI_INK, r.w - 46);
    }
  }
  /* Flat footer, clipped by the panel's own curved lower outline. */
  ui_round_fill(ctx, (rect_t){p.x + 1, p.y + 394, p.w - 2, 49}, 11, 0xE3DFD7);
  gfx_fill_rect(ctx, p.x + 1, p.y + 394, p.w - 2, 14, 0xE3DFD7);
  gem(ctx, p.x + 17, p.y + 407, UI_ACCENT);
  font_draw_text(ctx, p.x + 43, p.y + 409, "GemOS 1.1", 14, UI_INK);
  ghost(ctx, option_rect(p, CHOICE_RESTART), CHOICE_RESTART, "Restart", 14);
  ghost(ctx, option_rect(p, CHOICE_SHUTDOWN), CHOICE_SHUTDOWN, "Shut down", 14);
}

static void digits(char *out, unsigned value) {
  out[0] = (char)('0' + value / 10U % 10U);
  out[1] = (char)('0' + value % 10U);
}

static void draw_tray(gfx_context_t *ctx) {
  rect_t r = tray();
  char time[6] = "--:--";
  char date[11] = "RTC unset";
  if (clock_valid) {
    digits(time, clock_value.hour);
    digits(time + 3, clock_value.minute);
    digits(date, clock_value.day);
    date[2] = '.';
    digits(date + 3, clock_value.month);
    date[5] = '.';
    digits(date + 6, clock_value.year / 100U);
    digits(date + 8, clock_value.year);
  }
  if (usb_attached) icon_draw_outline(ctx, r.x + 5, r.y + 14, &icon_usb, UI_BAR_INK);
  int right = r.x + r.w - 12;
  font_draw_text(ctx, right - font_text_width(time, 15), r.y + 4, time, 15, UI_BAR_INK);
  font_draw_text(ctx, right - font_text_width(date, 12), r.y + 23, date, 12, UI_BAR_MUTED);
}

void shell_render(gfx_context_t *ctx) {
  rect_t button = start_button();
  if (ctx->clip_rect.y + ctx->clip_rect.h > bar_top() * ui_scale) {
    if (open || hover == CHOICE_CAPACITY) ui_round_fill(ctx, button, 8, UI_BAR_HI);
    gem(ctx, button.x + 12, button.y + 8, UI_ACCENT_DARK);
    draw_tray(ctx);
  }
  if (open) draw_panel(ctx);
}

void shell_clock_damage(void) { invalidate(tray()); }

void shell_tick(void) {
  rtc_date_t now;
  bool valid = rtc_read(&now) != RTC_UNSET;
  bool plugged = usb_port_attached();
  bool changed = plugged != usb_attached || valid != clock_valid ||
      (valid && (now.minute != clock_value.minute || now.hour != clock_value.hour ||
                 now.day != clock_value.day || now.month != clock_value.month ||
                 now.year != clock_value.year));
  usb_attached = plugged;
  clock_valid = valid;
  if (valid) clock_value = now;
  if (changed) shell_clock_damage();
}

static void date_app(void) { app_open("Date & Time"); }
static void wallpaper_app(void) { app_open("Wallpaper"); }
static void confirm_restart(void) { kernel_request_restart(); }

void shell_init(void) {
  menu_init();
  settings = menu_create();
  menu_add_item(settings, "Date & Time", date_app);
  menu_add_item(settings, "Wallpaper", wallpaper_app);
  restart = menu_create();
  menu_add_item(restart, "Restart now", confirm_restart);
  menu_add_item(restart, "Cancel", NULL);
  shell_tick();
}

int shell_add_app(const char *id, const char *title, menu_action_t action) {
  if (installed_count == INSTALLED_CAPACITY) return -1;
  int i = (int)installed_count++;
  installed[i].action = action;
  if (!strcmp(id, "rich-text")) rich_text = i;
  shell_rename_app(i, title);
  dock_damage();
  return i;
}

void shell_rename_app(int i, const char *title) {
  if (i < 0 || i >= (int)installed_count) return;
  strncpy(installed[i].label, title, sizeof(installed[i].label) - 1U);
  if (open) { update_choices(); invalidate(panel()); }
}

void shell_add_system_item(const char *title, menu_action_t action) {
  if (system_count == sizeof(system_items) / sizeof(system_items[0])) return;
  installed_t *item = &system_items[system_count++];
  strncpy(item->label, title, sizeof(item->label) - 1U);
  item->action = action;
  if (open) { update_choices(); invalidate(panel()); }
}

void shell_note_recent(const char *path) {
  unsigned n = 0;
  while (n < recent_count && strcmp(recent[n], path)) ++n;
  if (n == recent_count && recent_count < RECENT_CAPACITY) ++recent_count;
  if (n >= RECENT_CAPACITY) n = RECENT_CAPACITY - 1U;
  for (unsigned i = n; i > 0; --i) strcpy(recent[i], recent[i - 1U]);
  strncpy(recent[0], path, GEMFS_PATH_MAX - 1U);
  if (open) { update_choices(); invalidate(panel()); }
}

static void launch_file(const void *path) { (void)gui_open_path(path); }

void shell_open_window_menu(menu_t *menu, int x, int title_bottom) {
  rect_t bounds = wm_work_area();
  if (!menu || !menu->item_count) return;
  if (x + menu->width > bounds.w) x = bounds.w - menu->width;
  if (title_bottom + menu->height > bounds.h) title_bottom -= menu->height;
  menu_show(menu, x < 0 ? 0 : x, title_bottom < 0 ? 0 : title_bottom);
}

static void show_above_bar(menu_t *menu, int x) {
  if (menu) shell_open_window_menu(menu, x, bar_top() - menu->height - 8);
}

static void set_open(bool value) {
  if (open == value) return;
  open = value;
  if (open) {
    menu_hide();
    query_length = 0;
    query[0] = 0;
    page = 0;
    all = more = false;
    update_choices();
  }
  focused = hover = -1;
  invalidate(panel());
  invalidate(start_button());
}

void shell_close(void) { set_open(false); }

static void launch(int id) {
  if (id < 0 || !enabled(id)) return;
  if (id == CHOICE_ALL) {
    if ((page + 1) * PAGE_TILES < choice_count) ++page;
    else { all = !all && !more; more = false; page = 0; }
    update_choices();
    focused = -1;
    invalidate(panel());
    return;
  }
  if (id == CHOICE_MORE) {
    more = true;
    all = false;
    page = 0;
    update_choices();
    focused = -1;
    invalidate(panel());
    return;
  }
  shell_close();
  if (id == CHOICE_RESTART) show_above_bar(restart, 226);
  else if (id == CHOICE_SHUTDOWN) kernel_request_shutdown();
  else if (id == SETTINGS) show_above_bar(settings, 25);
  else if (id == RICH_TEXT) installed[rich_text].action();
  else if (id < FIRST_INSTALLED) app_open(builtins[id].name);
  else if (id < FIRST_SYSTEM) installed[id - FIRST_INSTALLED].action();
  else if (id < FIRST_RECENT) system_items[id - FIRST_SYSTEM].action();
  else {
    const char *path = recent[id - FIRST_RECENT];
    (void)disk_work_submit(launch_file, path, strlen(path) + 1U);
  }
}

const icon_t *shell_pin_icon(unsigned pin) { return builtins[pin].icon; }
const char *shell_pin_label(unsigned pin) { return builtins[pin].label; }
bool shell_pin_available(unsigned pin) { return enabled((int)pin); }
void shell_open_pin(unsigned pin) { launch((int)pin); }

static int hit(int x, int y) {
  rect_t r = start_button();
  if (rect_contains(&r, x, y)) return CHOICE_CAPACITY;
  if (!open) return -1;
  rect_t p = panel();
  for (int i = 0; i < PAGE_TILES; ++i) {
    r = tile(p, i);
    if (rect_contains(&r, x, y)) return tile_id(i);
  }
  for (int id = CHOICE_ALL; id <= CHOICE_SHUTDOWN; ++id) {
    if (id == CHOICE_MORE && (query_length || more || recent_count <= 2)) continue;
    r = option_rect(p, id);
    if (rect_contains(&r, x, y)) return id;
  }
  if (!query_length && !more) {
    for (unsigned i = 0; i < recent_count && i < 2; ++i) {
      r = option_rect(p, FIRST_RECENT + (int)i);
      if (rect_contains(&r, x, y)) return FIRST_RECENT + (int)i;
    }
  }
  return -1;
}

static void damage_choice(int id) {
  if (id < 0) return;
  if (id == CHOICE_CAPACITY) { invalidate(start_button()); return; }
  for (int i = 0; i < PAGE_TILES; ++i) {
    if (tile_id(i) == id) { invalidate(tile(panel(), i)); return; }
  }
  invalidate(option_rect(panel(), id));
}

static int selected_slot(void) {
  for (int slot = 0; slot < PAGE_TILES; ++slot)
    if (tile_id(slot) >= 0 && tile_id(slot) == focused) return slot;
  return -1;
}

static void select_slot(int key) {
  int max = choice_count - page * PAGE_TILES;
  if (max > PAGE_TILES) max = PAGE_TILES;
  if (max <= 0) return;
  int old = selected_slot();
  int step = key == GEMOS_KEY_UP ? -4 : key == GEMOS_KEY_DOWN ? 4 :
             key == GEMOS_KEY_LEFT ? -1 : 1;
  int next = old < 0 ? 0 : (old + step + max) % max;
  damage_choice(focused);
  focused = tile_id(next);
  damage_choice(focused);
}

static void handle_key(const event_t *event) {
  uint32_t key = event->data.key.character;
  if (key == GEMOS_KEY_ESC) { shell_close(); return; }
  if (key == GEMOS_KEY_ENTER) {
    if (focused >= 0) launch(focused);
    else for (int slot = 0; slot < PAGE_TILES && tile_id(slot) >= 0; ++slot)
      if (enabled(tile_id(slot))) { launch(tile_id(slot)); break; }
    return;
  }
  if (key >= GEMOS_KEY_UP && key <= GEMOS_KEY_RIGHT) {
    select_slot((int)key);
    return;
  }
  if (key == GEMOS_KEY_PAGE_DOWN || key == GEMOS_KEY_PAGE_UP) {
    if (key == GEMOS_KEY_PAGE_DOWN && (page + 1) * PAGE_TILES < choice_count) ++page;
    if (key == GEMOS_KEY_PAGE_UP && page) --page;
    focused = hover = -1;
    invalidate(panel());
    return;
  }
  if (key == GEMOS_KEY_BACKSPACE) {
    query_length = (unsigned)gemos_utf8_prev(query, query_length);
  } else if (gemos_utf8_printable(key) &&
             !(event->data.key.modifiers & (GEMOS_KEYMOD_CTRL | GEMOS_KEYMOD_ALT))) {
    char bytes[4];
    unsigned n = (unsigned)gemos_utf8_encode(key, bytes);
    if (query_length + n >= sizeof(query)) return;
    memcpy(query + query_length, bytes, n);
    query_length += n;
  } else return;
  query[query_length] = 0;
  page = 0;
  focused = hover = -1;
  update_choices();
  invalidate(panel());
}

bool shell_event(event_t *event) {
  if (event->type == EVENT_KEY_PRESS) {
    if (event->data.key.character == GEMOS_KEY_ESC &&
        (event->data.key.modifiers & GEMOS_KEYMOD_CTRL)) {
      set_open(!open);
      return true;
    }
    if (!open) return false;
    handle_key(event);
    return true;
  }
  if (event->type == EVENT_KEY_RELEASE) return open;
  if (event->type != EVENT_MOUSE_MOVE && event->type != EVENT_MOUSE_CLICK) return false;

  int x = event->data.mouse.x, y = event->data.mouse.y;
  int id = hit(x, y);
  rect_t p = panel();
  bool inside = open && rect_contains(&p, x, y);
  if (event->type == EVENT_MOUSE_MOVE) {
    if (hover != id) {
      damage_choice(hover);
      hover = id;
      damage_choice(hover);
    }
    return inside || id == CHOICE_CAPACITY;
  }
  if (event->data.mouse.button != MOUSE_BUTTON_LEFT) {
    shell_close();
    return inside;
  }
  if (id == CHOICE_CAPACITY) {
    set_open(!open);
    return true;
  }
  if (inside) { if (id >= 0) launch(id); return true; }
  if (open) { shell_close(); return true; }
  rect_t r = tray();
  if (rect_contains(&r, x, y)) { date_app(); return true; }
  return false;
}
