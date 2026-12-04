#include "system_ui.h"
#include "../../kernel/gfx/font/font.h"
#include "../../kernel/gui/wm/wm.h"
#include "../../kernel/include/heap.h"
#include "../../kernel/ui/theme.h"

void system_open(app_t *app, window_t **window, int width, int height) {
  if (*window) {
    wm_focus_window(*window);
    return;
  }
  window_t *win = kalloc(sizeof(*win));
  if (!win) {
    return;
  }
  window_init(win, 100, 78, width, height);
  win->flags = WINDOW_FLAG_NO_RESIZE;
  win->app = app;
  window_set_title(win, app->name);
  *window = win;
  wm_add_window(win);
}

void system_text(window_t *w, int x, int y, const char *s, uint32_t color) {
  font_draw_text_fit(&w->ctx, w->client_rect.x + x, w->client_rect.y + y,
                     s, 14, color, w->client_rect.w - x - 8);
}

void system_fill(window_t *w, int x, int y, int width, int height, uint32_t color) {
  gfx_fill_rect(&w->ctx, w->client_rect.x + x, w->client_rect.y + y,
                width, height, color);
}

void system_button(window_t *w, int x, int y, int width, const char *label) {
  system_fill(w, x, y, width, 30, UI_RULE);
  system_fill(w, x + 1, y + 1, width - 2, 28, UI_PAPER_SHADED);
  system_text(w, x + 9, y + 7, label, UI_INK);
}

int system_click(window_t *w, const event_t *e, int *x, int *y) {
  if (e->type != EVENT_MOUSE_CLICK || e->data.mouse.button != MOUSE_BUTTON_LEFT) {
    return 0;
  }
  *x = e->data.mouse.x - w->client_rect.x;
  *y = e->data.mouse.y - w->client_rect.y;
  return 1;
}

char *system_append(char *end, const char *text) {
  while (*text) {
    *end++ = *text++;
  }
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
  for (; digits > length; --digits) {
    *end++ = '0';
  }
  while (length) {
    *end++ = reversed[--length];
  }
  *end = '\0';
  return end;
}

char *system_mib(char *end, uint32_t kib) {
  end = system_number(end, kib / 1024, 10, 1);
  end = system_append(end, ".");
  return system_number(end, (kib % 1024) * 10 / 1024, 10, 1);
}
