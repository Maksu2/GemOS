#ifndef GEMOS_USERLAND_COMMON_UI_H
#define GEMOS_USERLAND_COMMON_UI_H

/* A window of GemOS 2.0 for programs in C: each frame is a list of labels
 * and controls that the system draws (window_abi.h). */

#include "../../kernel/ui/theme.h"
#include <gemos/sheet_abi.h>
#include <gemos/signs.h>
#include <gemos/user_api.h>
#include <gemos/window_abi.h>
#include <stdbool.h>
#include <string.h>

/* The system shows a text marked so in the chosen language. */
#define T(text) "\1" text

typedef struct { int32_t x, y, w, h; } ui_box_t;

typedef struct {
  gemos_draw_command_t list[GEMOS_DRAW_LIMIT];
  uint32_t count;
} ui_frame_t;

static inline bool ui_in(ui_box_t b, int32_t x, int32_t y) {
  return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h;
}

static inline void ui_add(ui_frame_t *f, uint32_t kind, ui_box_t b, uint32_t color, uint32_t value,
                          const char *text) {
  /* the system refuses what begins left of or above the window */
  if (f->count == GEMOS_DRAW_LIMIT || b.w <= 0 || b.h <= 0 || b.x < 0 || b.y < 0) return;
  gemos_draw_command_t *c = &f->list[f->count++];
  *c = (gemos_draw_command_t){kind, b.x, b.y, b.w, b.h, color, value, {0}};
  size_t n = text ? strlen(text) : 0;
  if (n >= GEMOS_DRAW_TEXT_BYTES) {
    n = GEMOS_DRAW_TEXT_BYTES - 1;
    while (n && ((uint8_t)text[n] & 0xc0U) == 0x80U) --n;
  }
  if (n) memcpy(c->text, text, n);
}

static inline void ui_fill(ui_frame_t *f, ui_box_t b, uint32_t color) { ui_add(f, GEMOS_DRAW_FILL, b, color, 0, 0); }
static inline void ui_round(ui_frame_t *f, ui_box_t b, uint32_t radius, uint32_t color) { ui_add(f, GEMOS_DRAW_ROUND, b, color, radius, 0); }
/* size: UI_TEXT and its like, GEMOS_TEXT_MIDDLE or _RIGHT with it */
static inline void ui_label(ui_frame_t *f, ui_box_t b, uint32_t size, uint32_t color, const char *text) { ui_add(f, GEMOS_DRAW_LABEL, b, color, size, text); }
static inline void ui_sign(ui_frame_t *f, int32_t x, int32_t y, int32_t size, uint32_t sign, uint32_t color) { ui_add(f, GEMOS_DRAW_SIGN, (ui_box_t){x, y, size, size}, color, sign, 0); }
static inline void ui_button(ui_frame_t *f, ui_box_t b, uint32_t look, const char *text) { ui_add(f, GEMOS_DRAW_BUTTON, b, 0, look, text); }
static inline void ui_tool(ui_frame_t *f, ui_box_t b, uint32_t look, uint32_t sign) { ui_add(f, GEMOS_DRAW_TOOL, b, sign, look, 0); }
static inline void ui_field(ui_frame_t *f, ui_box_t b, uint32_t look, const char *text) { ui_add(f, GEMOS_DRAW_FIELD, b, 0, look, text); }
static inline void ui_ring(ui_frame_t *f, ui_box_t b, uint32_t radius, uint32_t color) { ui_add(f, GEMOS_DRAW_RING, b, color, radius, 0); }
static inline void ui_pixels(ui_frame_t *f, ui_box_t b, uint32_t left, uint32_t top) { ui_add(f, GEMOS_DRAW_CANVAS, b, left | top << 16, 0, 0); }

static inline int32_t ui_width(const char *text, uint32_t size) { return gemos_syscall2(SYS_text_width, (uintptr_t)text, size); }
static inline int32_t ui_button_width(const char *text) { int32_t w = ui_width(text, UI_STRONG) + 26; return w < 64 ? 64 : w; }

/* A note at the bottom of the window */
static inline void ui_note(ui_frame_t *f, int32_t width, int32_t height, const char *text, bool error) {
  if (!text[0]) return;
  int32_t w = ui_width(text, UI_TEXT) + 32;
  if (w > width - 24) w = width - 24;
  ui_box_t b = {(width - w) / 2, height - 40, w, 30};
  ui_round(f, b, 9, UI_RING);
  ui_round(f, (ui_box_t){b.x + 1, b.y + 1, b.w - 2, b.h - 2}, 8, UI_SIDE);
  ui_label(f, (ui_box_t){b.x + 12, b.y, b.w - 24, b.h}, UI_TEXT | GEMOS_TEXT_MIDDLE, error ? UI_ERROR : UI_INK, text);
}

static inline int32_t ui_open(const char *title, uint32_t width, uint32_t height, uint32_t icon) {
  return gemos_syscall4(SYS_window_open, (uintptr_t)title, width, height, icon | GEMOS_WINDOW_UNICODE | GEMOS_WINDOW_UNIFIED);
}
static inline int32_t ui_show(int32_t window, const ui_frame_t *f) { return gemos_syscall3(SYS_window_present, (uintptr_t)window, (uintptr_t)f->list, f->count); }
static inline int32_t ui_sheet(int32_t window, const gemos_sheet_t *sheet) { return gemos_syscall2(SYS_window_sheet, (uintptr_t)window, (uintptr_t)sheet); }
static inline int32_t ui_answer(int32_t window, char path[128]) { return gemos_syscall2(SYS_window_answer, (uintptr_t)window, (uintptr_t)path); }
static inline int32_t ui_actions(int32_t window, const gemos_window_menu_t *menu) { return gemos_syscall2(SYS_window_actions, (uintptr_t)window, (uintptr_t)menu); }

static inline void ui_ask_path(int32_t window, uint32_t kind, const char *path, const char *endings) {
  static gemos_sheet_t sheet;
  memset(&sheet, 0, sizeof(sheet));
  sheet.kind = kind;
  strncpy(sheet.path, path, sizeof(sheet.path) - 1);
  strncpy(sheet.endings, endings, sizeof(sheet.endings) - 1);
  (void)ui_sheet(window, &sheet);
}

/* "Save changes in X?": answers 1 save, 2 do not, 3 go back */
static inline void ui_ask_unsaved(int32_t window, const char *name) {
  static gemos_sheet_t sheet;
  memset(&sheet, 0, sizeof(sheet));
  sheet.sign = GEMOS_SIGN_WARN;
  strcpy(sheet.title, T("Save changes in %?") "\2");
  strncpy(sheet.title + strlen(sheet.title), name, 60);
  strcpy(sheet.text, T("Without saving they will be lost."));
  strcpy(sheet.button[0], T("Save"));
  strcpy(sheet.button[1], T("Don't save"));
  strcpy(sheet.button[2], T("Cancel"));
  (void)ui_sheet(window, &sheet);
}

/* The name without its folder and its ending */
static inline void ui_stem(const char *path, char *out, size_t room) {
  const char *slash = strrchr(path, '/');
  strncpy(out, slash ? slash + 1 : path, room - 1);
  out[room - 1] = '\0';
  char *dot = strrchr(out, '.');
  if (dot && dot != out) *dot = '\0';
}

#endif
