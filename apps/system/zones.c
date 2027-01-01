#include "zones.h"
#include "../../kernel/gui/wm/wm.h"
#include "../../kernel/include/gui_loop.h"
#include "../../kernel/include/heap.h"
#include <string.h>

void zones_begin(zones_t *z, window_t *window) {
  z->window = window;
  z->count = 0;
}

int zones_add(zones_t *z, int id, rect_t r) {
  if (z->count < ZONES_MAX) {
    z->list[z->count].r = r;
    z->list[z->count++].id = id;
  }
  if (z->held) return z->held == id && z->hot == id ? 2 : 0;
  return z->hot == id;
}

int zones_at(const zones_t *z, int x, int y) {
  for (int i = z->count - 1; i >= 0; --i) {
    rect_t r = z->list[i].r;
    if (rect_contains(&r, x, y)) return z->list[i].id;
  }
  return 0;
}

bool zones_bar_control(const zones_t *z, int x, int y) { return zones_at(z, x, y) != 0; }

static void damage(const zones_t *z, int id) {
  for (int i = 0; id && i < z->count; ++i) {
    rect_t r = z->list[i].r;
    if (z->list[i].id == id) kernel_damage(r.x - 4, r.y - 4, r.w + 8, r.h + 8);
  }
}

int zones_event(zones_t *z, const event_t *event) {
  if (event->type != EVENT_MOUSE_MOVE && event->type != EVENT_MOUSE_CLICK &&
      event->type != EVENT_MOUSE_RELEASE) return 0;
  int id = zones_at(z, event->data.mouse.x, event->data.mouse.y), was = z->held;
  if (event->type == EVENT_MOUSE_CLICK) {
    if (event->data.mouse.button != MOUSE_BUTTON_LEFT) return 0;
    z->held = id;
  } else if (event->type == EVENT_MOUSE_RELEASE) {
    z->held = 0;
  }
  if (id != z->hot || was != z->held) {
    damage(z, z->hot);
    damage(z, id);
    z->hot = id;
  }
  return event->type == EVENT_MOUSE_RELEASE && was && was == id ? id : 0;
}

window_t *system_open(app_t *app, window_t **window, const char *title, int width, int height,
                      uint32_t flags) {
  if (*window) {
    wm_restore_window(*window);
    return NULL;
  }
  window_t *win = kalloc(sizeof(*win));
  if (!win) return NULL;
  rect_t area = wm_work_area();
  window_init(win, (area.w - width) / 2, (area.h - height) / 2, width, height);
  win->flags = flags;
  win->app = app;
  win->min_width = width < 480 ? width : 480;
  win->min_height = height < 320 ? height : 320;
  window_update_rects(win);
  window_set_title(win, title);
  *window = win;
  wm_add_window(win);
  return win;
}

char *system_append(char *end, const char *text) {
  while (*text) *end++ = *text++;
  *end = '\0';
  return end;
}

char *system_number(char *end, uint32_t number, unsigned base, unsigned digits) {
  char reversed[10];
  unsigned length = 0;
  do {
    reversed[length++] = "0123456789ABCDEF"[number % base];
    number /= base;
  } while (number);
  for (; digits > length; --digits) *end++ = '0';
  while (length) *end++ = reversed[--length];
  *end = '\0';
  return end;
}

char *system_size(char *end, uint32_t kib) {
  const char *unit = " MB";
  uint32_t tenths = kib / 1024 * 10 + kib % 1024 * 10 / 1024;
  if (kib >= 1024U * 1024U) { unit = " GB"; tenths = kib / 1024 * 10 / 1024; }
  end = system_number(end, tenths / 10, 10, 1);
  if (tenths % 10 && (kib >= 1024U * 1024U || tenths < 1000)) {
    *end++ = ui_words_polish() ? ',' : '.';
    *end++ = (char)('0' + tenths % 10);
  }
  return system_append(end, unit);
}

int system_paragraph(gfx_context_t *ctx, int x, int y, int width, int pace, const char *text,
                     int size, uint32_t color) {
  char line[160];
  size_t length = 0;
  text = ui_words(text);
  while (*text) {
    const char *end = text;
    while (*end && *end != ' ') ++end;
    size_t word = (size_t)(end - text), was = length;
    if (length + word + 2 > sizeof(line)) break;
    if (length) line[length++] = ' ';
    memcpy(line + length, text, word);
    length += word;
    line[length] = '\0';
    if (was && font_text_width(line, size) > width) {
      line[was] = '\0';
      font_label(ctx, (rect_t){x, y, width + 8, pace}, line, size, color, 0);
      y += pace;
      memcpy(line, text, word);
      length = word;
      line[length] = '\0';
    }
    text = *end ? end + 1 : end;
  }
  if (length) {
    font_label(ctx, (rect_t){x, y, width + 8, pace}, line, size, color, 0);
    y += pace;
  }
  return y;
}

void system_question(zones_t *z, unsigned sign, bool red, const char *title, const char *text,
                     const char *yes) {
  window_t *w = z->window;
  rect_t f = w->frame_rect, sheet = {f.x + (f.w - 380) / 2, f.y + (f.h - 146) / 2, 380, 146};
  z->count = 0; /* nothing under the question answers */
  ui_sheet(&w->ctx, f, sheet);
  sign_draw(&w->ctx, sheet.x + 22, sheet.y + 22, 32, sign, red ? UI_ERROR : UI_ACCENT);
  font_label(&w->ctx, (rect_t){sheet.x + 70, sheet.y + 17, 290, 24}, title, UI_TITLE, UI_INK, 0);
  system_paragraph(&w->ctx, sheet.x + 70, sheet.y + 46, 290, 19, text, UI_TEXT, UI_MUTED);
  int width = ui_button_width(yes);
  rect_t r = {sheet.x + 362 - width, sheet.y + 102, width, UI_CONTROL_HEIGHT};
  ui_button(&w->ctx, r, yes, red ? GEMOS_LOOK_RED : GEMOS_LOOK_MAIN, zones_add(z, ZONE_YES, r));
  width = ui_button_width(T("Cancel"));
  r = (rect_t){r.x - 8 - width, r.y, width, r.h};
  ui_button(&w->ctx, r, T("Cancel"), 0, zones_add(z, ZONE_NO, r));
}
