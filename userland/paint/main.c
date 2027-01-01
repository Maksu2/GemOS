/* Paint: a picture, six tools, twelve colours. The system draws the window;
 * the picture is the window's own pixels. */
#include "../common/malloc.h"
#include "../common/ui.h"
#include <gemos/bmp.h>
#include <gemos/image.h>
#include <gemos/paths.h>

enum { WIDTH = 696, HEIGHT = 490, LEFT = 54, TOP = 40, UNDO = 12, NEW_W = 600, NEW_H = 370 };
typedef enum { BRUSH, ERASER, LINE, RECTANGLE, ELLIPSE, BUCKET, TOOLS } tool_t;
typedef enum { NEXT_NONE, NEXT_CLOSE, NEXT_NEW, NEXT_OPEN } next_t;
typedef enum { SHEET_NONE, SHEET_UNSAVED, SHEET_OPEN, SHEET_SAVE } sheet_t;

static const uint32_t signs[TOOLS] = {GEMOS_SIGN_BRUSH, GEMOS_SIGN_ERASER, GEMOS_SIGN_LINE_TOOL,
                                      GEMOS_SIGN_RECT_TOOL, GEMOS_SIGN_ELLIPSE, GEMOS_SIGN_BUCKET};
static const uint32_t paints[] = {0x17171c, 0xffffff, 0x8d929c, 0xb3202e, 0xf0642f, 0xf7c948,
                                  0x3d9a50, 0x1d9fb0, 0x2a55b8, 0x6c3fb0, 0xe58bb4, 0x8a5a3c};
static const int32_t widths[] = {2, 5, 9, 14};
enum { PAINTS = sizeof(paints) / sizeof(paints[0]), WIDTHS = sizeof(widths) / sizeof(widths[0]) };

static ui_frame_t frame;
static int32_t window, width = WIDTH, height = HEIGHT;
static gemos_surface_t image, shown; /* shown: with the shape being drawn */
static uint32_t *past[UNDO], *ahead[UNDO];
static unsigned past_count, ahead_count;
static int saved_at; /* how many steps back or ahead the saved picture is */
static tool_t tool;
static unsigned color = 8, thick = 1;
static uint32_t picked; /* a colour taken from the picture, or 0xffffffff */
static gemos_point_t origin, from, last;
static bool dragging, done, dirty = true;
static char path[128];
static const char *note = "";
static bool note_error;
static next_t next;
static sheet_t sheet;

static int32_t min(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t max(int32_t a, int32_t b) { return a > b ? a : b; }
static void say(const char *text, bool error) { note = text; note_error = error; dirty = true; }
static void log_line(const char *line) { (void)gemos_debug_write(line, strlen(line)); }
static bool touched(void) { return saved_at != 0; }
static uint32_t ink(void) { return tool == ERASER ? 0xffffffU : picked != 0xffffffffU ? picked : paints[color]; }
static int32_t stroke(void) { return tool == ERASER ? widths[thick] * 2 : widths[thick]; }

/* ---- the layout ---- */

static ui_box_t ground(void) { return (ui_box_t){LEFT, TOP, width - 66, height - 92}; }

static ui_box_t easel(void) { /* the picture on the ground, or the part of it in view */
  ui_box_t g = ground();
  int32_t w = min(g.w, image.width), h = min(g.h, image.height);
  return (ui_box_t){g.x + (g.w - w) / 2, g.y + (g.h - h) / 2, w, h};
}

static ui_box_t tool_box(unsigned i) { return (ui_box_t){10, TOP + (int32_t)i * 40, 36, 36}; }
static ui_box_t paint_box(unsigned i) { return (ui_box_t){LEFT + (int32_t)i * 29, height - 42, 29, 30}; }
static ui_box_t width_box(unsigned i) { return (ui_box_t){width - 146 + (int32_t)i * 32, height - 41, 28, 28}; }
static ui_box_t save_box(void) {
  int32_t w = ui_button_width(T("Save"));
  return (ui_box_t){width - GEMOS_WINDOW_BUTTONS - 27 - w, 6, w, UI_CONTROL_HEIGHT};
}
static ui_box_t undo_box(void) { return (ui_box_t){save_box().x - 66, 6, 28, 28}; }
static ui_box_t redo_box(void) { return (ui_box_t){save_box().x - 36, 6, 28, 28}; }

static void disc(int32_t x, int32_t y, int32_t r, uint32_t c) {
  ui_round(&frame, (ui_box_t){x - r, y - r, 2 * r, 2 * r}, (uint32_t)r, c);
}

static void render(void) {
  char name[64];
  frame.count = 0;
  ui_fill(&frame, (ui_box_t){0, 0, width, height}, UI_PAPER);
  if (path[0]) ui_stem(path, name, sizeof(name));
  else strcpy(name, T("Untitled"));
  int32_t room = undo_box().x - 44, w = min(ui_width(name, UI_STRONG), room);
  ui_label(&frame, (ui_box_t){20, 0, room, GEMOS_WINDOW_BAR}, UI_STRONG, UI_MUTED, name);
  if (touched()) ui_round(&frame, (ui_box_t){20 + w + 7, 17, 6, 6}, 3, UI_ACCENT);
  ui_tool(&frame, undo_box(), past_count ? 0 : GEMOS_LOOK_OFF, GEMOS_SIGN_UNDO);
  ui_tool(&frame, redo_box(), ahead_count ? 0 : GEMOS_LOOK_OFF, GEMOS_SIGN_REDO);
  ui_button(&frame, save_box(), GEMOS_LOOK_MAIN, T("Save"));
  for (unsigned i = 0; i < TOOLS; ++i)
    ui_tool(&frame, tool_box(i), i == (unsigned)tool ? GEMOS_LOOK_CHOSEN : 0, signs[i]);
  ui_box_t e = easel();
  ui_round(&frame, ground(), 9, UI_SIDE);
  if (e.w < ground().w && e.h < ground().h) ui_ring(&frame, (ui_box_t){e.x - 1, e.y - 1, e.w + 2, e.h + 2}, 0, UI_RING);
  ui_pixels(&frame, e, (uint32_t)origin.x, (uint32_t)origin.y);
  for (unsigned i = 0; i < PAINTS; ++i) {
    ui_box_t b = paint_box(i);
    bool chosen = i == color && picked == 0xffffffffU;
    int32_t x = b.x + 14, y = b.y + 15;
    if (chosen) { disc(x, y, 13, UI_ACCENT); disc(x, y, 11, UI_PAPER); }
    if (i < 2) disc(x, y, chosen ? 9 : 10, UI_RING_HOVER);
    disc(x, y, (chosen ? 9 : 10) - (i < 2), paints[i]);
  }
  if (picked != 0xffffffffU) { /* the colour taken from the picture */
    int32_t x = paint_box(PAINTS).x + 14, y = height - 27;
    disc(x, y, 13, UI_ACCENT);
    disc(x, y, 11, UI_PAPER);
    disc(x, y, 9, picked);
  }
  for (unsigned i = 0; i < WIDTHS; ++i) {
    ui_box_t b = width_box(i);
    ui_add(&frame, GEMOS_DRAW_ROW, b, 0, i == thick ? GEMOS_LOOK_CHOSEN : 0, 0);
    int32_t r = widths[i] / 2;
    disc(b.x + 14, b.y + 14, r, i == thick ? UI_ACCENT : UI_INK);
  }
  ui_note(&frame, width, height - 48, note, note_error);
  if (ui_show(window, &frame) < 0) gemos_exit(3);
}

/* ---- the picture ---- */

static void put(gemos_canvas_rect_t r) { /* this part of shown to the window */
  int32_t x = max(0, r.x), y = max(0, r.y);
  r.w = min(shown.width, r.x + r.w) - x;
  r.h = min(shown.height, r.y + r.h) - y;
  r.x = x;
  r.y = y;
  if (r.w <= 0 || r.h <= 0) return;
  if (gemos_canvas_present(window, &shown, r) != GEMOS_OK) gemos_exit(2);
}

static void restore(gemos_canvas_rect_t r) { gemos_draw_blit(&shown, (gemos_point_t){r.x, r.y}, &image, r); }

static void put_all(void) {
  gemos_canvas_rect_t all = {0, 0, image.width, image.height};
  restore(all);
  put(all);
}

static void forget(uint32_t **list, unsigned *count) { while (*count) free(list[--*count]); }

static bool take(gemos_surface_t new_image, const char *new_path) {
  size_t bytes = (size_t)new_image.width * new_image.height * 4U;
  uint32_t *pixels = malloc(bytes);
  if (!pixels || gemos_syscall3(SYS_window_pixels, (uintptr_t)window, (uint32_t)new_image.width,
                                (uint32_t)new_image.height) != GEMOS_OK) {
    free(pixels);
    free(new_image.pixels);
    return false;
  }
  forget(past, &past_count);
  forget(ahead, &ahead_count);
  free(image.pixels);
  free(shown.pixels);
  image = new_image;
  shown = (gemos_surface_t){pixels, image.width, image.height, image.width};
  origin = (gemos_point_t){0, 0};
  saved_at = 0;
  strcpy(path, new_path);
  put_all();
  dirty = true;
  return true;
}

static bool blank(void) {
  uint32_t *pixels = malloc((size_t)NEW_W * NEW_H * 4U);
  if (!pixels) return false;
  gemos_surface_t paper = {pixels, NEW_W, NEW_H, NEW_W};
  gemos_draw_fill(&paper, (gemos_canvas_rect_t){0, 0, NEW_W, NEW_H}, 0xffffff);
  return take(paper, "");
}

static uint32_t *copy_of_image(void) {
  size_t bytes = (size_t)image.width * image.height * 4U;
  uint32_t *copy = malloc(bytes);
  while (!copy && past_count) { /* the oldest step makes room */
    free(past[0]);
    memmove(past, past + 1, --past_count * sizeof(past[0]));
    copy = malloc(bytes);
  }
  if (copy) memcpy(copy, image.pixels, bytes);
  return copy;
}

/* Before a change: the picture as it was can come back */
static void keep(void) {
  uint32_t *copy = copy_of_image();
  forget(ahead, &ahead_count);
  if (copy) {
    if (past_count == UNDO) {
      free(past[0]);
      memmove(past, past + 1, --past_count * sizeof(past[0]));
    }
    past[past_count++] = copy;
  }
  saved_at = saved_at < 0 ? 1000 : saved_at + 1; /* the saved picture was ahead: gone */
  note = "";
  dirty = true;
}

static void step(uint32_t **here, unsigned *here_count, uint32_t **there, unsigned *there_count, int by) {
  if (!*here_count) return;
  uint32_t *pixels = here[--*here_count];
  there[(*there_count)++] = image.pixels; /* both lists hold UNDO steps in all */
  image.pixels = pixels;
  saved_at += by;
  put_all();
  dirty = true;
  log_line(by < 0 ? "[PAINT] Undo\n" : "[PAINT] Redo\n");
}

static void undo(void) { step(past, &past_count, ahead, &ahead_count, -1); }
static void redo(void) { step(ahead, &ahead_count, past, &past_count, 1); }

/* ---- files ---- */

static const char *reason(int32_t error) {
  switch (error) {
  case GEMOS_ERR_NOENT: return T("It is not there any more");
  case GEMOS_ERR_TOO_BIG: return T("This picture is too large");
  case GEMOS_ERR_FORMAT: return T("GemOS cannot read this picture");
  case GEMOS_ERR_NOMEM: return T("There is not enough memory");
  default: return T("That did not work");
  }
}

static bool open_image(const char *name) {
  gemos_surface_t loaded;
  int32_t result = gemos_image_open(name, GEMOS_CANVAS_MAX_WIDTH, GEMOS_CANVAS_MAX_HEIGHT, &loaded);
  if (result == GEMOS_OK && !take(loaded, name)) result = GEMOS_ERR_NOMEM;
  if (result != GEMOS_OK) { say(reason(result), true); log_line("[PAINT] Open refused\n"); return false; }
  log_line(gemos_image_suffix(name, ".bmp") ? "[PAINT] Opened BMP\n" : "[PAINT] Opened image\n");
  return true;
}

static bool save_to(const char *name) {
  uint8_t *encoded;
  size_t length;
  bool png = gemos_image_suffix(name, ".png");
  int result = png ? gemos_png_encode(&image, &encoded, &length) : gemos_bmp_encode(&image, &encoded, &length);
  if (result != GEMOS_OK) { say(reason(result), true); return false; }
  int32_t wrote = gemos_file_write(name, (const char *)encoded, length);
  free(encoded);
  if (wrote != (int32_t)length) {
    say(wrote == GEMOS_ERR_TOO_BIG ? T("The disk is full") : T("That did not work"), true);
    return false;
  }
  if (name != path) strcpy(path, name);
  saved_at = 0;
  say("", false);
  log_line(png ? "[PAINT] Saved PNG\n" : "[PAINT] Saved BMP\n");
  return true;
}

static void carry_on(void) {
  next_t what = next;
  next = NEXT_NONE;
  if (what == NEXT_CLOSE) done = true;
  if (what == NEXT_NEW && !blank()) say(T("There is not enough memory"), true);
  if (what == NEXT_OPEN) {
    sheet = SHEET_OPEN;
    ui_ask_path(window, GEMOS_SHEET_OPEN, path[0] ? path : GEMOS_HOME_PATH, ".png.bmp.jpg.jpeg");
  }
}

static void request(next_t what) {
  next = what;
  if (!touched()) { carry_on(); return; }
  char name[64];
  if (path[0]) ui_stem(path, name, sizeof(name));
  else strcpy(name, T("Untitled"));
  sheet = SHEET_UNSAVED;
  ui_ask_unsaved(window, name);
}

static void save_as(void) {
  char name[128];
  strcpy(name, path[0] ? path : GEMOS_HOME_PATH "/Obraz.png");
  char *dot = strrchr(name, '.');
  if (dot && !gemos_image_suffix(name, ".bmp")) strcpy(dot, ".png");
  sheet = SHEET_SAVE;
  ui_ask_path(window, GEMOS_SHEET_SAVE, name, ".png.bmp");
}

static void save(void) {
  if (!gemos_image_suffix(path, ".png") && !gemos_image_suffix(path, ".bmp")) save_as();
  else if (save_to(path)) carry_on();
  else next = NEXT_NONE;
}

static void answered(uint32_t answer) {
  sheet_t was = sheet;
  char chosen[128];
  sheet = SHEET_NONE;
  dirty = true;
  if (was == SHEET_UNSAVED) {
    if (answer == 1) save();
    else if (answer == 2) carry_on();
    else next = NEXT_NONE;
    return;
  }
  if (answer != 1 || ui_answer(window, chosen) < 0) { next = NEXT_NONE; return; }
  if (was == SHEET_OPEN) (void)open_image(chosen);
  else if (save_to(chosen)) carry_on();
  else next = NEXT_NONE;
}

/* ---- drawing with the pointer ---- */

static gemos_point_t point(int32_t x, int32_t y) {
  ui_box_t e = easel();
  return (gemos_point_t){origin.x + min(e.w - 1, max(0, x - e.x)), origin.y + min(e.h - 1, max(0, y - e.y))};
}

static gemos_canvas_rect_t around(gemos_point_t a, gemos_point_t b) {
  int32_t pad = stroke() + 1, x = min(a.x, b.x) - pad, y = min(a.y, b.y) - pad;
  return (gemos_canvas_rect_t){x, y, max(a.x, b.x) + pad - x + 1, max(a.y, b.y) + pad - y + 1};
}

/* A round pen: a disc at every step of the way */
static void pen(const gemos_surface_t *s, gemos_point_t a, gemos_point_t b) {
  int32_t dx = b.x - a.x, dy = b.y - a.y, steps = max(max(dx, -dx), max(dy, -dy)), d = stroke();
  for (int32_t i = 0; i <= steps; ++i) {
    int32_t x = a.x + (steps ? dx * i / steps : 0), y = a.y + (steps ? dy * i / steps : 0);
    gemos_draw_round(s, (gemos_canvas_rect_t){x - d / 2, y - d / 2, d, d}, min(d / 2, 19), ink());
  }
}

static void shape(const gemos_surface_t *s, gemos_point_t a, gemos_point_t b) {
  int32_t x = min(a.x, b.x), y = min(a.y, b.y);
  switch (tool) {
  case RECTANGLE:
    gemos_draw_rect(s, (gemos_canvas_rect_t){x, y, max(a.x, b.x) - x + 1, max(a.y, b.y) - y + 1}, stroke(), ink());
    break;
  case ELLIPSE: gemos_draw_ellipse(s, a, b, stroke(), ink()); break;
  default: pen(s, a, b); break;
  }
}

static void pour(gemos_point_t at) {
  if (image.pixels[at.y * image.stride + at.x] == ink()) return;
  keep();
  gemos_canvas_rect_t changed;
  if (gemos_draw_flood(&image, at, ink(), &changed) != GEMOS_OK) { undo(); say(T("There is not enough memory"), true); return; }
  restore(changed);
  put(changed);
}

static void press(int32_t x, int32_t y) {
  if (ui_in(save_box(), x, y)) { save(); return; }
  if (ui_in(undo_box(), x, y)) { undo(); return; }
  if (ui_in(redo_box(), x, y)) { redo(); return; }
  for (unsigned i = 0; i < TOOLS; ++i)
    if (ui_in(tool_box(i), x, y)) { tool = (tool_t)i; dirty = true; return; }
  for (unsigned i = 0; i < PAINTS; ++i)
    if (ui_in(paint_box(i), x, y)) { color = i; picked = 0xffffffffU; dirty = true; return; }
  for (unsigned i = 0; i < WIDTHS; ++i)
    if (ui_in(width_box(i), x, y)) { thick = i; dirty = true; return; }
  if (!ui_in(easel(), x, y)) return;
  from = last = point(x, y);
  if (tool == BUCKET) { pour(from); return; }
  keep();
  dragging = true;
  if (tool <= ERASER) { pen(&image, from, from); restore(around(from, from)); put(around(from, from)); }
}

static void move(int32_t x, int32_t y) {
  gemos_point_t to = point(x, y);
  if (!dragging || (to.x == last.x && to.y == last.y)) return;
  if (tool <= ERASER) {
    pen(&image, last, to);
    restore(around(last, to));
    put(around(last, to));
  } else {
    gemos_canvas_rect_t old = around(from, last), now = around(from, to);
    restore(old);
    shape(&shown, from, to);
    put(old);
    put(now);
  }
  last = to;
}

static void release(void) {
  if (!dragging) return;
  dragging = false;
  if (tool > ERASER) {
    shape(&image, from, last);
    restore(around(from, last));
    put(around(from, last));
  }
}

static void pan(int32_t dx, int32_t dy) {
  ui_box_t e = easel();
  origin.x = max(0, min(image.width - e.w, origin.x + dx));
  origin.y = max(0, min(image.height - e.h, origin.y + dy));
  dirty = true;
}

static void command(uint32_t key, bool shift) {
  switch (key | 32U) {
  case 'n': request(NEXT_NEW); break;
  case 'o': request(NEXT_OPEN); break;
  case 's': if (shift) save_as(); else save(); break;
  case 'q': request(NEXT_CLOSE); break;
  case 'z': if (shift) redo(); else undo(); break;
  case 'y': redo(); break;
  }
}

static void handle(const gemos_console_event_t *event) {
  int32_t x = (int32_t)event->key_code, y = (int32_t)event->character;
  uint32_t key = event->character;
  switch (event->type) {
  case GEMOS_CONSOLE_EVENT_KEY:
    if (dragging) break;
    if (event->modifiers & GEMOS_KEYMOD_CTRL) command(key, (event->modifiers & GEMOS_KEYMOD_SHIFT) != 0);
    else if (key >= '1' && key < '1' + TOOLS) { tool = (tool_t)(key - '1'); dirty = true; }
    else if (key == GEMOS_KEY_LEFT) pan(-32, 0);
    else if (key == GEMOS_KEY_RIGHT) pan(32, 0);
    else if (key == GEMOS_KEY_UP) pan(0, -32);
    else if (key == GEMOS_KEY_DOWN) pan(0, 32);
    else if (key == GEMOS_KEY_ESC) say("", false);
    break;
  case GEMOS_CONSOLE_EVENT_CLOSE_REQUEST: request(NEXT_CLOSE); break;
  case GEMOS_WINDOW_RESIZE: width = x; height = y; pan(0, 0); break;
  case GEMOS_WINDOW_LEFT_PRESS: press(x, y); break;
  case GEMOS_WINDOW_RIGHT_PRESS: /* takes a colour from the picture */
    if (ui_in(easel(), x, y)) {
      gemos_point_t at = point(x, y);
      picked = image.pixels[at.y * image.stride + at.x] & 0xffffffU;
      dirty = true;
    }
    break;
  case GEMOS_WINDOW_POINTER_MOVE: move(x, y); break;
  case GEMOS_WINDOW_LEFT_RELEASE: release(); break;
  case GEMOS_WINDOW_ANSWER: answered(event->key_code); break;
  case GEMOS_WINDOW_MENU_ACTION: command(event->key_code == 'a' ? 's' : event->key_code, event->key_code == 'a'); break;
  default: break;
  }
}

int main(int argc, char **argv) {
  static const gemos_window_menu_t commands = {.count = 3, .items = {
      {'n', T("New picture")}, {'o', T("Open")}, {'a', T("Save as")}}};
  picked = 0xffffffffU;
  window = ui_open(T("Paint"), WIDTH, HEIGHT, GEMOS_ICON_PAINT);
  if (window < 0) return 1;
  (void)ui_actions(window, &commands);
  if (!blank()) return 1;
  if (argc > 1 && argv[1][0]) (void)open_image(argv[1]);
  log_line("[PAINT] Ready\n");
  for (;;) {
    if (done) return 0;
    if (dirty) { render(); dirty = false; }
    gemos_console_event_t event;
    int32_t ready = gemos_console_wait_event(window, &event, GEMOS_WAIT_FOREVER);
    while (ready == 1 && !done) {
      handle(&event);
      ready = gemos_console_poll_event(window, &event);
    }
    if (ready < 0) return 2;
  }
}
