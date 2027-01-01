#include "topbar.h"

#include "../../../drivers/rtc.h"
#include "../../../drivers/serial.h"
#include "../../../drivers/usb.h"
#include "../../../drivers/vbe.h"
#include "../../app/app_manager.h"
#include "../../fs/disk_work.h"
#include "../../fs/gemfs.h"
#include "../../include/gui_loop.h"
#include "../../syscall.h"
#include "../../ui/dock/dock.h"
#include "../../ui/kit.h"
#include "../../ui/ui_scale.h"
#include "../../ui/words.h"
#include "../../setup/setup.h"
#include "../desktop.h"
#include "../wm/wm.h"
#include <gemos/console_abi.h>
#include <gemos/utf8.h>
#include <string.h>

#define WIDTH 480
#define FIELD 48
#define PACE 40
#define FOOT 43
#define RECENT_CAPACITY 6
#define INSTALLED_CAPACITY 8
#define CHOICE_CAPACITY 32
#define FOUND_LIMIT 7 /* once something is typed */

typedef struct {
  const char *label, *name;
  const icon_t *icon;
} builtin_t;

/* The first eight are in the dock, in this order. */
static const builtin_t builtins[] = {
    {T("Files"), "Files", &icon_files},
    {T("Editor"), "Text Editor", &icon_textedit},
    {T("Terminal"), "User Terminal", &icon_terminal},
    {T("Rich Text"), NULL, &icon_richtext},
    {T("Paint"), "Paint", &icon_paint},
    {T("Photos"), "Photos", &icon_photos},
    {T("Tasks"), "Task Manager", &icon_task},
    {T("Settings"), "Settings", &icon_settings},
    {T("Versions"), "Version Manager", &icon_versions},
    {T("Log"), "Log Viewer", &icon_log},
};
#define BUILTINS (sizeof(builtins) / sizeof(builtins[0]))

typedef struct {
  char label[32];
  menu_action_t action;
} installed_t;

enum { RICH_TEXT = 3, FIRST_INSTALLED = 10, FIRST_SYSTEM = 18, FIRST_RECENT = 20,
       RESTART = 30, POWER_OFF = 31 };
static installed_t installed[INSTALLED_CAPACITY], system_items[2];
static unsigned installed_count, system_count;
static int rich_text = -1;
static char recent[RECENT_CAPACITY][GEMFS_PATH_MAX];
static unsigned recent_count;
static char query[48];
static unsigned query_length;
static int choices[CHOICE_CAPACITY], choice_count, chosen, hover = -1;
static bool open;
static rtc_date_t clock_value;
static bool clock_valid;

static int screen_w(void) { return (int)(vbe_get_width() / ui_scale); }
static int screen_h(void) { return (int)(vbe_get_height() / ui_scale); }

static void invalidate(rect_t r) { kernel_damage(r.x, r.y, r.w, r.h); }

static const char *name_of_path(const char *path) {
  const char *leaf = strrchr(path, '/');
  return leaf ? leaf + 1 : path;
}

static const char *label(int id) {
  if (id >= RESTART) return id == RESTART ? T("Restart") : T("Shut down");
  if (id < FIRST_INSTALLED) return builtins[id].label;
  if (id < FIRST_SYSTEM) return installed[id - FIRST_INSTALLED].label;
  if (id < FIRST_RECENT) return system_items[id - FIRST_SYSTEM].label;
  return name_of_path(recent[id - FIRST_RECENT]);
}

static bool has_ending(const char *path, const char *ending) {
  size_t n = strlen(path), m = strlen(ending);
  if (n < m) return false;
  for (path += n - m; *ending; ++path, ++ending)
    if ((*path | 32) != (*ending | 32)) return false;
  return true;
}

static const icon_t *choice_icon(int id) {
  static const icon_t again = {GEMOS_SIGN_RESTART}, power = {GEMOS_SIGN_POWER};
  if (id >= RESTART) return id == RESTART ? &again : &power;
  if (id < FIRST_INSTALLED) return builtins[id].icon;
  if (id < FIRST_SYSTEM) return &icon_package;
  if (id < FIRST_RECENT) return &icon_setup;
  const char *path = recent[id - FIRST_RECENT];
  if (has_ending(path, ".rtf")) return &icon_richtext;
  if (has_ending(path, ".png") || has_ending(path, ".jpg") || has_ending(path, ".bmp"))
    return &icon_photos;
  return &icon_textfile;
}

static bool enabled(int id) { return id != RICH_TEXT || rich_text >= 0; }

/* Small letters, and Polish ones without their marks: "zdj" finds Zdjęcia,
 * "zakladki" finds Zakładki. */
static uint32_t folded(uint32_t c) {
  static const uint16_t marks[][2] = {
      {0x104, 'a'}, {0x105, 'a'}, {0x106, 'c'}, {0x107, 'c'}, {0x118, 'e'}, {0x119, 'e'},
      {0x141, 'l'}, {0x142, 'l'}, {0x143, 'n'}, {0x144, 'n'}, {0xd3, 'o'}, {0xf3, 'o'},
      {0x15a, 's'}, {0x15b, 's'}, {0x179, 'z'}, {0x17a, 'z'}, {0x17b, 'z'}, {0x17c, 'z'}};
  if (c >= 'A' && c <= 'Z') return c + 32;
  for (unsigned i = 0; i < sizeof(marks) / sizeof(marks[0]); ++i)
    if (marks[i][0] == c) return marks[i][1];
  return c;
}

static bool matches(const char *text) {
  text = ui_words(text);
  while (*text) {
    const char *a = text, *b = query;
    while (*b && *a && folded(gemos_utf8_znext(&a)) == folded(gemos_utf8_znext(&b))) {
      if (!*b) return true;
    }
    (void)gemos_utf8_znext(&text);
  }
  return !query_length;
}

static void add_choice(int id) {
  int limit = query_length ? FOUND_LIMIT : CHOICE_CAPACITY;
  if (choice_count < limit && enabled(id) && matches(label(id))) choices[choice_count++] = id;
}

static int columns(void) { return query_length ? 1 : 2; }
static int rows(void) {
  int n = (choice_count + columns() - 1) / columns();
  return n ? n : 1;
}

static rect_t panel(void) {
  int h = FIELD + 14 + rows() * PACE + 50;
  int y = screen_h() * 262 / 600 - h / 2;
  return (rect_t){(screen_w() - WIDTH) / 2, y < 16 ? 16 : y, WIDTH, h};
}

static rect_t tile(rect_t p, int i) {
  int w = (WIDTH - 20) / columns();
  return (rect_t){p.x + 11 + i % columns() * w, p.y + FIELD + 7 + i / columns() * PACE, w - 2, PACE - 2};
}

static rect_t foot(rect_t p, int id) {
  int off = font_text_width(T("Shut down"), UI_TEXT) + 40;
  int again = font_text_width(T("Restart"), UI_TEXT) + 40;
  int right = p.x + p.w - 10 - (id == RESTART ? off : 0), w = id == RESTART ? again : off;
  return (rect_t){right - w, p.y + p.h - 37, w, 30};
}

static void damage_panel(void) { invalidate(ui_shadow_bounds(panel(), &ui_shadow_start)); }

static void update_choices(void) {
  damage_panel();
  choice_count = 0;
  for (int id = 0; id < (int)BUILTINS; ++id) add_choice(id);
  for (int i = 0; i < (int)installed_count; ++i)
    if (i != rich_text) add_choice(FIRST_INSTALLED + i);
  for (int i = 0; i < (int)system_count; ++i) add_choice(FIRST_SYSTEM + i);
  for (int i = 0; query_length && i < (int)recent_count; ++i) add_choice(FIRST_RECENT + i);
  for (int id = RESTART; query_length && id <= POWER_OFF; ++id) add_choice(id);
  if (chosen >= choice_count) chosen = 0;
  damage_panel();
}

static void draw_panel(gfx_context_t *ctx) {
  rect_t p = panel(), all = ui_shadow_bounds(p, &ui_shadow_start), clip;
  rect_t px = {all.x * ui_scale, all.y * ui_scale, all.w * ui_scale, all.h * ui_scale};
  if (!rect_intersect(&px, &ctx->clip_rect, &clip)) return;
  ui_shadow(ctx, p, UI_SHEET_RADIUS, &ui_shadow_start);
  ui_round_fill(ctx, p, UI_SHEET_RADIUS, UI_PAPER);
  sign_draw(ctx, p.x + 18, p.y + FIELD / 2 - 10, 20, GEMOS_SIGN_SEARCH, UI_MUTED);
  rect_t field = {p.x + 50, p.y, p.w - 80, FIELD};
  int end = font_label(ctx, field, query_length ? query : T("Search"), UI_LARGE,
                       query_length ? UI_INK : UI_MUTED, 0);
  gfx_fill_rect(ctx, query_length ? end + 1 : p.x + 47, p.y + FIELD / 2 - 10, 1, 20, UI_ACCENT);
  ui_rule(ctx, p.x, p.y + FIELD, p.w);
  if (!choice_count)
    font_label(ctx, (rect_t){p.x + 20, p.y + FIELD + 7, p.w - 40, PACE}, T("Nothing like that here"),
               UI_TEXT, UI_MUTED, 1);
  for (int i = 0; i < choice_count; ++i) {
    rect_t r = tile(p, i);
    if (i == chosen) ui_round_fill(ctx, r, 8, UI_PICK);
    icon_draw(ctx, r.x + 10, r.y + 7, 24, choice_icon(choices[i]));
    font_label(ctx, (rect_t){r.x + 46, r.y, r.w - 56, r.h}, label(choices[i]),
               i == chosen ? UI_STRONG : UI_TEXT, UI_INK, 0);
  }
  ui_rule(ctx, p.x, p.y + p.h - FOOT, p.w);
  font_label(ctx, (rect_t){p.x + 20, p.y + p.h - FOOT, 120, FOOT}, "GemOS 2.0", UI_SMALL, UI_MUTED, 0);
  for (int id = RESTART; id <= POWER_OFF; ++id) {
    rect_t r = foot(p, id);
    ui_row(ctx, r, 0, hover == id);
    sign_draw(ctx, r.x + 9, r.y + 7, 16, id == RESTART ? GEMOS_SIGN_RESTART : GEMOS_SIGN_POWER, UI_MUTED);
    font_label(ctx, (rect_t){r.x + 30, r.y, r.w - 32, r.h}, id == RESTART ? T("Restart") : T("Shut down"),
               UI_TEXT, UI_INK, 0);
  }
  ui_round_ring(ctx, p, UI_SHEET_RADIUS, 1, UI_LINE);
}

/* ---- the clock, straight on the desktop ---- */

static rect_t tray(void) { return (rect_t){screen_w() - 108, screen_h() - 60, 108, 54}; }

static char *put(char *out, const char *text) {
  while (*text) *out++ = *text++;
  *out = '\0';
  return out;
}

void shell_date_text(char *out, unsigned year, unsigned month, unsigned day) {
  static const char *const days[] = {T("Sun,"), T("Mon,"), T("Tue,"), T("Wed,"), T("Thu,"), T("Fri,"), T("Sat,")};
  static const char *const months[] = {T("Jan"), T("Feb"), T("Mar"), T("Apr"), T("May"), T("Jun"),
                                       T("Jul"), T("Aug"), T("Sep"), T("Oct"), T("Nov"), T("Dec")};
  static const uint8_t shift[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  unsigned y = month < 3 ? year - 1 : year;
  unsigned week = (y + y / 4 - y / 100 + y / 400 + shift[(month - 1) % 12] + day) % 7;
  out = put(out, ui_words(days[week]));
  *out++ = ' ';
  if (day > 9) *out++ = (char)('0' + day / 10);
  *out++ = (char)('0' + day % 10);
  *out++ = ' ';
  (void)put(out, ui_words(months[(month - 1) % 12]));
}

static void draw_clock(gfx_context_t *ctx) {
  rect_t r = tray();
  char time[6] = "--:--", date[40] = "";
  if (clock_valid) {
    char *out = time;
    if (clock_value.hour > 9) *out++ = (char)('0' + clock_value.hour / 10);
    *out++ = (char)('0' + clock_value.hour % 10);
    *out++ = ':';
    *out++ = (char)('0' + clock_value.minute / 10);
    *out++ = (char)('0' + clock_value.minute % 10);
    *out = '\0';
    shell_date_text(date, clock_value.year, clock_value.month, clock_value.day);
  }
  if (desktop_has_picture())
    ui_round_veil(ctx, (rect_t){r.x + 8, r.y + 4, r.w - 20, r.h - 8}, 12, 0, 97);
  font_label(ctx, (rect_t){r.x, r.y + 6, r.w - 20, 22}, time, UI_TITLE, 0xffffff, 2);
  font_label(ctx, (rect_t){r.x, r.y + 28, r.w - 20, 18}, date, UI_SMALL, 0xffffff, 2);
}

void shell_render(gfx_context_t *ctx) {
  if (setup_mode()) { /* only the installer is there */
    sign_draw(ctx, screen_w() / 2 - 22, screen_h() / 2 - 259, 44, GEMOS_SIGN_GEM, 0xffffff);
    return;
  }
  if (ctx->clip_rect.y + ctx->clip_rect.h > tray().y * ui_scale &&
      ctx->clip_rect.x + ctx->clip_rect.w > tray().x * ui_scale) draw_clock(ctx);
  if (open) draw_panel(ctx);
}

void shell_clock_damage(void) { invalidate(tray()); }

void shell_tick(void) {
  rtc_date_t now;
  bool valid = rtc_read(&now) != RTC_UNSET;
  bool changed = valid != clock_valid ||
      (valid && (now.minute != clock_value.minute || now.hour != clock_value.hour ||
                 now.day != clock_value.day || now.month != clock_value.month ||
                 now.year != clock_value.year));
  clock_valid = valid;
  if (valid) clock_value = now;
  if (changed) shell_clock_damage();
}

/* ---- what is in Start ---- */

void shell_init(void) {
  menu_init();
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
  if (open) update_choices();
}

void shell_add_system_item(const char *title, menu_action_t action) {
  if (system_count == sizeof(system_items) / sizeof(system_items[0])) return;
  installed_t *item = &system_items[system_count++];
  strncpy(item->label, title, sizeof(item->label) - 1U);
  item->action = action;
  if (open) update_choices();
}

void shell_note_recent(const char *path) {
  unsigned n = 0;
  while (n < recent_count && strcmp(recent[n], path)) ++n;
  if (n == recent_count && recent_count < RECENT_CAPACITY) ++recent_count;
  if (n >= RECENT_CAPACITY) n = RECENT_CAPACITY - 1U;
  for (unsigned i = n; i > 0; --i) strcpy(recent[i], recent[i - 1U]);
  strncpy(recent[0], path, GEMFS_PATH_MAX - 1U);
  if (open) update_choices();
}

static void launch_file(const void *path) { (void)gui_open_path(path); }

void shell_open_window_menu(menu_t *menu, int x, int title_bottom) {
  rect_t bounds = wm_work_area();
  if (!menu || !menu->item_count) return;
  int w = menu_width(menu);
  if (x + w > bounds.w) x = bounds.w - w;
  if (title_bottom + menu->height > bounds.h) title_bottom -= menu->height;
  menu_show(menu, x < 0 ? 0 : x, title_bottom < 0 ? 0 : title_bottom);
}

static void set_open(bool value) {
  if (open == value) return;
  if (!value) damage_panel();
  open = value;
  hover = -1;
  chosen = 0;
  if (open) {
    menu_hide();
    query_length = 0;
    query[0] = 0;
    update_choices();
  }
  dock_damage_start();
}

void shell_close(void) { set_open(false); }
void shell_toggle(void) { set_open(!open); }
bool shell_is_open(void) { return open; }

static void launch(int id) {
  if (id < 0 || (id < RESTART && !enabled(id))) return;
  shell_close();
  if (id == RESTART) kernel_request_restart();
  else if (id == POWER_OFF) kernel_request_shutdown();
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
bool shell_pin_available(unsigned pin) { return enabled((int)pin); }
void shell_open_pin(unsigned pin) { launch((int)pin); }

/* ---- pointer and keys ---- */

static int tile_at(int x, int y) {
  rect_t p = panel();
  for (int i = 0; i < choice_count; ++i) {
    rect_t r = tile(p, i);
    if (rect_contains(&r, x, y)) return i;
  }
  return -1;
}

static void choose(int i) {
  if (i < 0 || i >= choice_count || i == chosen) return;
  rect_t p = panel();
  invalidate(tile(p, chosen));
  chosen = i;
  invalidate(tile(p, chosen));
}

static void handle_key(const event_t *event) {
  uint32_t key = event->data.key.character;
  int across = columns() == 2 ? 1 : 0, down = columns();
  switch (key) {
  case GEMOS_KEY_ESC: shell_close(); return;
  case GEMOS_KEY_ENTER: if (choice_count) launch(choices[chosen]); return;
  case GEMOS_KEY_UP: choose(chosen - down); return;
  case GEMOS_KEY_DOWN: choose(chosen + down); return;
  case GEMOS_KEY_LEFT: choose(chosen - across); return;
  case GEMOS_KEY_RIGHT: choose(chosen + across); return;
  }
  if (key == GEMOS_KEY_BACKSPACE) {
    query_length = (unsigned)gemos_utf8_prev(query, query_length);
  } else if (gemos_utf8_printable(key) &&
             !(event->data.key.modifiers & (GEMOS_KEYMOD_CTRL | GEMOS_KEYMOD_ALT))) {
    char bytes[4];
    unsigned n = (unsigned)gemos_utf8_encode(key, bytes);
    if (query_length + n >= sizeof(query)) return;
    damage_panel();
    memcpy(query + query_length, bytes, n);
    query_length += n;
  } else return;
  damage_panel();
  query[query_length] = 0;
  chosen = 0;
  update_choices();
}

bool shell_event(event_t *event) {
  if (setup_mode()) return false;
  if (event->type == EVENT_KEY_PRESS) {
    if (event->data.key.character == GEMOS_KEY_ESC &&
        (event->data.key.modifiers & GEMOS_KEYMOD_CTRL)) {
      shell_toggle();
      return true;
    }
    if (!open) return false;
    handle_key(event);
    return true;
  }
  if (event->type == EVENT_KEY_RELEASE) return open;
  if (event->type != EVENT_MOUSE_MOVE && event->type != EVENT_MOUSE_CLICK) return false;
  int x = event->data.mouse.x, y = event->data.mouse.y;
  if (event->type == EVENT_MOUSE_CLICK) {
    rect_t r = tray();
    if (!open) {
      if (event->data.mouse.button != MOUSE_BUTTON_LEFT || !rect_contains(&r, x, y)) return false;
      app_open("Settings");
      return true;
    }
  }
  if (!open) return false;
  rect_t p = panel();
  bool inside = rect_contains(&p, x, y);
  int button = -1;
  for (int id = RESTART; id <= POWER_OFF; ++id) {
    rect_t r = foot(p, id);
    if (rect_contains(&r, x, y)) button = id;
  }
  if (event->type == EVENT_MOUSE_MOVE) {
    if (button != hover) {
      if (hover >= 0) invalidate(foot(p, hover));
      hover = button;
      if (hover >= 0) invalidate(foot(p, hover));
    }
    choose(tile_at(x, y));
    return inside;
  }
  if (!inside || event->data.mouse.button != MOUSE_BUTTON_LEFT) {
    /* the gem closes Start itself */
    if (y < wm_work_area().h) { shell_close(); return true; }
    return false;
  }
  if (button >= 0) launch(button);
  else if (tile_at(x, y) >= 0) launch(choices[tile_at(x, y)]);
  return true;
}
