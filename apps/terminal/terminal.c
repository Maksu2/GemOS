/* Log: what the kernel has said since the start, newest at the bottom. */
#include "terminal.h"
#include "../system/zones.h"
#include "../../drivers/serial.h"
#include "../../kernel/app/app_manager.h"
#include "../../kernel/gfx/primitives.h"
#include "../../kernel/gui/wm/wm.h"
#include "../../kernel/include/heap.h"
#include <gemos/console_abi.h>
#include <string.h>

#define PACE 19
#define CELL 8

enum { FIND = 1, ALL = 2, WRONG = 3 };

static app_t log_app;
static window_t *window;
static zones_t zones;
static uint32_t lines_shown;
static char query[24];
static bool finding, only_wrong;
static int back; /* lines up from the newest */

static bool contains(const char *line, const char *word) {
  for (; *line; ++line) {
    size_t n = 0;
    while (word[n] && line[n]) {
      char a = line[n], b = word[n];
      if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
      if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
      if (a != b) break;
      ++n;
    }
    if (!word[n]) return true;
  }
  return !*word;
}

static bool is_wrong(const char *line) {
  static const char *const words[] = {"panic", "fail", "error", "refused", "damaged", "fault", "not saved"};
  for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); ++i)
    if (contains(line, words[i])) return true;
  return false;
}

static bool wanted(const char *line) {
  return *line && (!only_wrong || is_wrong(line)) && contains(line, query);
}

static void render(window_t *w) {
  gfx_context_t *ctx = &w->ctx;
  rect_t f = w->frame_rect;
  lines_shown = klog_get_lines_written();
  zones_begin(&zones, w);
  gfx_fill_rect(ctx, f.x, f.y, f.w, f.h, UI_PAPER);
  font_label(ctx, (rect_t){f.x + 20, f.y, 90, UI_BAR_HEIGHT}, T("Log"), UI_STRONG, UI_MUTED, 0);
  int right = f.x + f.w - 90;
  rect_t field = {right - 168, f.y + 6, 158, UI_CONTROL_HEIGHT};
  ui_field(ctx, field, query[0] ? query : T("Search"),
           GEMOS_LOOK_SEARCH | (query[0] ? 0 : GEMOS_LOOK_HINT) | (finding ? GEMOS_LOOK_FOCUS : 0),
           zones_add(&zones, FIND, field));
  rect_t parts = {right - 336, f.y + 6, 156, UI_CONTROL_HEIGHT};
  ui_round_fill(ctx, parts, UI_CONTROL_RADIUS, UI_BUTTON);
  for (int i = 0; i < 2; ++i) {
    rect_t r = {parts.x + i * 78, parts.y, 78, parts.h};
    ui_segment(ctx, r, i ? T("Errors") : T("Everything"), only_wrong == (i == 1) ? GEMOS_LOOK_CHOSEN : 0,
               zones_add(&zones, ALL + i, r));
  }
  rect_t page = {f.x + 12, f.y + 44, f.w - 24, f.h - 56};
  ui_round_fill(ctx, page, 9, UI_SIDE);
  int fit = (page.h - 12) / PACE, found = 0, total = klog_get_line_count();
  for (int i = 0; i < total; ++i) found += wanted(klog_get_line(i));
  if (!found) {
    font_label(ctx, page, T("Nothing like that here"), UI_TEXT, UI_MUTED, 1);
    return;
  }
  if (back > found - fit) back = found > fit ? found - fit : 0;
  int skip = found > fit ? found - fit - back : 0, row = 0;
  for (int i = 0; i < total && row < fit; ++i) {
    const char *line = klog_get_line(i);
    if (!wanted(line) || skip-- > 0) continue;
    int x = page.x + 22, y = page.y + 8 + row++ * PACE;
    bool wrong = is_wrong(line);
    if (wrong) ui_round_fill(ctx, (rect_t){page.x + 9, y + 6, 6, 6}, 3, UI_DANGER);
    for (; *line && x + CELL < page.x + page.w - 6; x += CELL)
      font_draw_cell(ctx, x, y, CELL, (uint8_t)*line++, UI_TEXT, wrong ? UI_ERROR : UI_INK);
  }
}

static bool changed(void) { return window && klog_get_lines_written() != lines_shown; }

static void handle(window_t *w, event_t *event) {
  int hit = zones_event(&zones, event);
  if (event->type == EVENT_KEY_PRESS) {
    uint32_t key = event->data.key.character;
    size_t n = strlen(query);
    int page = (w->frame_rect.h - 68) / PACE - 1;
    if (key == GEMOS_KEY_PAGE_UP) back += page;
    else if (key == GEMOS_KEY_PAGE_DOWN) back = back > page ? back - page : 0;
    else if (key == GEMOS_KEY_UP) ++back;
    else if (key == GEMOS_KEY_DOWN) back -= back > 0;
    else if (key == GEMOS_KEY_HOME) back = 1 << 20;
    else if (key == GEMOS_KEY_END) back = 0;
    else if (key == GEMOS_KEY_ESC) { query[0] = '\0'; finding = false; }
    else if (key == GEMOS_KEY_BACKSPACE && n) query[n - 1] = '\0';
    else if (key >= 32 && key < 127 && n + 1 < sizeof(query)) {
      query[n] = (char)key;
      query[n + 1] = '\0';
      finding = true;
    } else return;
  } else if (event->type == EVENT_MOUSE_CLICK && finding && zones.hot != FIND) finding = false;
  else if (!hit) return;
  else if (hit == FIND) finding = true;
  else { only_wrong = hit == WRONG; back = 0; }
  wm_damage_app_clients(&log_app);
}

static bool bar_control(window_t *w, int x, int y) { (void)w; return zones_bar_control(&zones, x, y); }

static void open(void) {
  if (!window) { query[0] = '\0'; finding = only_wrong = false; back = 0; }
  window_t *w = system_open(&log_app, &window, T("Log"), 608, 404, WINDOW_FLAG_UNIFIED);
  if (w) w->bar_control = bar_control;
  serial_print("[Terminal] Window opened\n");
}

static void close(window_t *w) { window = NULL; kfree(w); }

static app_t log_app = {.name = "Log Viewer", .icon = &icon_log, .open = open, .render = render,
                        .handle_event = handle, .close = close, .changed = changed};

void terminal_register(void) { app_register(&log_app); }
