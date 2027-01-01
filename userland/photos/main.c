/* Photos: one picture at a time, the others of its folder next to it. Also
 * the program that decodes the wallpaper (argv[0], wallpaper_abi.h). */
#include "../common/malloc.h"
#include "../common/ui.h"
#include <gemos/fs_abi.h>
#include <gemos/image.h>
#include <gemos/paths.h>
#include <gemos/wallpaper_abi.h>

enum { WIDTH = 608, HEIGHT = 460, TOP = 40, PILL_W = 262, PILL_H = 38, ZOOMS = 9, PLAIN = 3 };
/* Steps of a quarter around the size that fits, in 1/1000 */
static const int32_t steps[ZOOMS] = {512, 640, 800, 1000, 1250, 1563, 1953, 2441, 3052};

static ui_frame_t frame;
static int32_t window, width = WIDTH, height = HEIGHT;
static gemos_surface_t image, shown;
static int32_t room_w, room_h; /* the window's pixels */
static char path[128];
static unsigned turns, zoom = PLAIN;
static int32_t pan_x, pan_y, percent;
static bool dirty = true, stale = true;
static const char *note = "";
static bool note_error;

static int32_t min(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t max(int32_t a, int32_t b) { return a > b ? a : b; }
static void report(const char *line) { (void)gemos_debug_write(line, strlen(line)); }
static void say(const char *text, bool error) { note = text; note_error = error; dirty = true; }

static ui_box_t ground(void) { return (ui_box_t){12, TOP, width - 24, height - 52}; }
static ui_box_t edit_box(void) {
  int32_t w = ui_button_width(T("Edit"));
  return (ui_box_t){width - GEMOS_WINDOW_BUTTONS - 27 - w, 6, w, UI_CONTROL_HEIGHT};
}
static ui_box_t pill(void) {
  ui_box_t g = ground();
  return (ui_box_t){(width - PILL_W) / 2, g.y + g.h - PILL_H - 10, PILL_W, PILL_H};
}
enum { PREVIOUS, SMALLER, LARGER, FIT, TURN, NEXT, TOOLS };
static ui_box_t tool_box(unsigned i) {
  static const int16_t at[TOOLS] = {6, 46, 124, 156, 188, 228};
  return (ui_box_t){pill().x + at[i], pill().y + 5, 28, 28};
}

/* ---- the picture, scaled into the window's pixels ---- */

static uint32_t sample(int32_t x, int32_t y) { /* x, y in the turned picture */
  int32_t w = image.width, h = image.height, a = x, b = y;
  if (turns == 1) { a = y; b = h - 1 - x; }
  else if (turns == 2) { a = w - 1 - x; b = h - 1 - y; }
  else if (turns == 3) { a = w - 1 - y; b = x; }
  return image.pixels[b * image.stride + a];
}

static void scale(void) {
  ui_box_t g = ground();
  int32_t rw = turns & 1U ? image.height : image.width, rh = turns & 1U ? image.width : image.height;
  int32_t fit = min(min((g.w - 24) * 1000 / rw, (g.h - 78) * 1000 / rh), 1000);
  percent = max(1, fit * steps[zoom] / 1000);
  int32_t w = max(1, rw * percent / 1000), h = max(1, rh * percent / 1000);
  int32_t vw = min(min(w, g.w), (int32_t)GEMOS_CANVAS_MAX_WIDTH), vh = min(min(h, g.h), (int32_t)GEMOS_CANVAS_MAX_HEIGHT);
  pan_x = max(0, min(w - vw, pan_x));
  pan_y = max(0, min(h - vh, pan_y));
  if (vw > room_w || vh > room_h) {
    int32_t nw = max(vw, room_w), nh = max(vh, room_h);
    uint32_t *pixels = malloc((size_t)nw * nh * 4U);
    if (!pixels || gemos_syscall3(SYS_window_pixels, (uintptr_t)window, (uint32_t)nw, (uint32_t)nh) != GEMOS_OK) {
      free(pixels);
      say(T("There is not enough memory"), true);
      return;
    }
    free(shown.pixels);
    shown.pixels = pixels;
    room_w = nw;
    room_h = nh;
  }
  shown.width = vw;
  shown.height = vh;
  shown.stride = room_w;
  /* a smaller picture takes the mean of four points under each pixel */
  int32_t half = percent < 900 ? 250000 / percent : 0;
  for (int32_t y = 0; y < vh; ++y) {
    int32_t sy = (y + pan_y) * 1000 / percent, sy2 = min(rh - 1, sy + (half + 499) / 500);
    uint32_t *row = shown.pixels + y * room_w;
    if (sy >= rh) sy = rh - 1;
    for (int32_t x = 0; x < vw; ++x) {
      int32_t sx = (x + pan_x) * 1000 / percent;
      if (sx >= rw) sx = rw - 1;
      if (!half) { row[x] = sample(sx, sy); continue; }
      int32_t sx2 = min(rw - 1, sx + (half + 499) / 500);
      uint32_t a = sample(sx, sy), b = sample(sx2, sy), c = sample(sx, sy2), d = sample(sx2, sy2);
      uint32_t rb = ((a & 0xff00ffU) + (b & 0xff00ffU) + (c & 0xff00ffU) + (d & 0xff00ffU)) >> 2 & 0xff00ffU;
      uint32_t green = ((a & 0xff00U) + (b & 0xff00U) + (c & 0xff00U) + (d & 0xff00U)) >> 2 & 0xff00U;
      row[x] = rb | green;
    }
  }
  if (gemos_canvas_present(window, &shown, (gemos_canvas_rect_t){0, 0, vw, vh}) != GEMOS_OK) gemos_exit(2);
}

static void render(void) {
  ui_box_t g = ground(), p = pill();
  frame.count = 0;
  ui_fill(&frame, (ui_box_t){0, 0, width, height}, UI_PAPER);
  char name[64] = T("Photos");
  if (path[0]) ui_stem(path, name, sizeof(name));
  ui_label(&frame, (ui_box_t){20, 0, edit_box().x - 30, GEMOS_WINDOW_BAR}, UI_STRONG, UI_MUTED, name);
  ui_round(&frame, g, 9, UI_SIDE);
  if (image.pixels) {
    ui_button(&frame, edit_box(), 0, T("Edit"));
    int32_t y = zoom == PLAIN ? g.y + (g.h - 54 - shown.height) / 2 : g.y + (g.h - shown.height) / 2;
    ui_pixels(&frame, (ui_box_t){g.x + (g.w - shown.width) / 2, max(g.y, y), shown.width, shown.height}, 0, 0);
    static const uint32_t signs[TOOLS] = {GEMOS_SIGN_BACK, GEMOS_SIGN_MIN, GEMOS_SIGN_PLUS, GEMOS_SIGN_FIT,
                                          GEMOS_SIGN_RESTART, GEMOS_SIGN_NEXT};
    ui_round(&frame, p, 19, UI_RING);
    ui_round(&frame, (ui_box_t){p.x + 1, p.y + 1, p.w - 2, p.h - 2}, 18, UI_PAPER);
    for (unsigned i = 0; i < TOOLS; ++i) ui_tool(&frame, tool_box(i), 0, signs[i]);
    char text[12];
    int32_t value = (percent + 5) / 10, n = 0;
    char digits[6];
    do digits[n++] = (char)('0' + value % 10); while (value /= 10);
    for (int32_t i = 0; i < n; ++i) text[i] = digits[n - 1 - i];
    strcpy(text + n, "%");
    ui_label(&frame, (ui_box_t){p.x + 74, p.y, 50, p.h}, UI_STRONG | GEMOS_TEXT_MIDDLE, UI_INK, text);
  } else {
    ui_label(&frame, (ui_box_t){g.x, g.y, g.w, g.h - 40}, UI_TEXT | GEMOS_TEXT_MIDDLE, UI_MUTED, T("No picture is open"));
    int32_t w = ui_button_width(T("Open"));
    ui_button(&frame, (ui_box_t){(width - w) / 2, g.y + g.h / 2, w, UI_CONTROL_HEIGHT}, GEMOS_LOOK_MAIN, T("Open"));
  }
  ui_note(&frame, width, height - 60, note, note_error);
  if (ui_show(window, &frame) < 0) gemos_exit(3);
}

/* ---- files ---- */

static bool supported(const char *name) {
  return gemos_image_suffix(name, ".png") || gemos_image_suffix(name, ".jpg") ||
         gemos_image_suffix(name, ".jpeg") || gemos_image_suffix(name, ".bmp");
}

static int set_wallpaper(const char *name, const gemos_surface_t *from, bool again) {
  gemos_wallpaper_t request = {from->pixels, (uint32_t)from->width, (uint32_t)from->height, (uint32_t)from->stride, name, again};
  return gemos_syscall1(SYS_wallpaper, (uintptr_t)&request);
}

static int apply_wallpaper(const char *name, bool again) {
  gemos_surface_t loaded;
  int result = gemos_image_open(name, GEMOS_CANVAS_MAX_WIDTH, GEMOS_CANVAS_MAX_HEIGHT, &loaded);
  if (result == GEMOS_OK) {
    result = set_wallpaper(name, &loaded, again);
    free(loaded.pixels);
  }
  if (result != GEMOS_OK) report("[WALLPAPER] Image unavailable; using current background\n");
  return result == GEMOS_OK ? 0 : 1;
}

static void load(const char *name) {
  gemos_surface_t loaded;
  int result = gemos_image_open(name, GEMOS_CANVAS_MAX_WIDTH, GEMOS_CANVAS_MAX_HEIGHT, &loaded);
  if (result != GEMOS_OK) {
    say(result == GEMOS_ERR_FORMAT ? T("GemOS cannot read this picture") :
        result == GEMOS_ERR_TOO_BIG ? T("This picture is too large") :
        result == GEMOS_ERR_NOENT ? T("It is not there any more") : T("That did not work"), true);
    report("[PHOTOS] Open refused\n");
    return;
  }
  free(image.pixels);
  image = loaded;
  strcpy(path, name);
  turns = 0;
  zoom = PLAIN;
  pan_x = pan_y = 0;
  stale = dirty = true;
  note = "";
  report("[PHOTOS] Opened image\n");
}

/* The picture before or after this one in its folder, around the ends */
static void neighbour(bool forward) {
  const char *slash = strrchr(path, '/');
  if (!slash) return;
  char folder[128], first[GEMOS_NAME_BYTES] = "", previous[GEMOS_NAME_BYTES] = "", target[GEMOS_NAME_BYTES] = "";
  size_t prefix = (size_t)(slash - path) + 1;
  memcpy(folder, path, prefix);
  folder[prefix > 1 ? prefix - 1 : 1] = '\0';
  bool found = false;
  for (uint32_t at = 0;;) {
    static gemos_directory_page_t page;
    if (gemos_syscall3(SYS_directory_read, (uintptr_t)folder, at, (uintptr_t)&page) != GEMOS_OK) return;
    for (uint32_t i = 0; i < page.count; ++i) {
      const char *name = page.entries[i].name;
      if (page.entries[i].type != GEMOS_FILE || !supported(name)) continue;
      if (!first[0]) strcpy(first, name);
      if (found && forward && !target[0]) strcpy(target, name);
      if (!strcmp(name, slash + 1)) {
        found = true;
        if (!forward && previous[0]) strcpy(target, previous);
      }
      strcpy(previous, name);
    }
    at += page.count;
    if (!page.count || at >= page.total) break;
  }
  if (!target[0]) strcpy(target, forward ? first : previous);
  if (!target[0] || !strcmp(target, slash + 1) || prefix + strlen(target) >= sizeof(folder)) return;
  memcpy(folder, path, prefix);
  strcpy(folder + prefix, target);
  load(folder);
}

static void open_sheet(void) { ui_ask_path(window, GEMOS_SHEET_OPEN, path[0] ? path : GEMOS_HOME_PATH, ".png.jpg.jpeg.bmp"); }

static void wallpaper(void) {
  if (!image.pixels) return;
  int result = set_wallpaper(path, &image, false);
  say(result == GEMOS_OK ? T("This is the wallpaper now") : result == GEMOS_ERR_NOMEM ? T("There is not enough memory") :
                                                            T("That did not work"), result != GEMOS_OK);
}

static void act(unsigned i) {
  if (!image.pixels) return;
  note = "";
  switch (i) {
  case PREVIOUS: neighbour(false); return;
  case NEXT: neighbour(true); return;
  case SMALLER: if (zoom) --zoom; break;
  case LARGER: if (zoom + 1 < ZOOMS) ++zoom; break;
  case FIT: zoom = PLAIN; pan_x = pan_y = 0; break;
  case TURN: turns = (turns + 1U) & 3U; pan_x = pan_y = 0; report("[PHOTOS] Rotated\n"); break;
  }
  stale = dirty = true;
}

static bool handle(const gemos_console_event_t *event) {
  static bool dragging;
  static int32_t last_x, last_y;
  int32_t x = (int32_t)event->key_code, y = (int32_t)event->character;
  switch (event->type) {
  case GEMOS_CONSOLE_EVENT_CLOSE_REQUEST: return false;
  case GEMOS_CONSOLE_EVENT_KEY:
    switch (event->character) {
    case 'o': case 'O': open_sheet(); break;
    case GEMOS_KEY_PAGE_UP: act(PREVIOUS); break;
    case GEMOS_KEY_PAGE_DOWN: act(NEXT); break;
    case 'r': case 'R': act(TURN); break;
    case '0': act(FIT); break;
    case '+': case '=': act(LARGER); break;
    case '-': act(SMALLER); break;
    case GEMOS_KEY_LEFT: if (zoom <= PLAIN) act(PREVIOUS); else { pan_x -= 48; stale = dirty = true; } break;
    case GEMOS_KEY_RIGHT: if (zoom <= PLAIN) act(NEXT); else { pan_x += 48; stale = dirty = true; } break;
    case GEMOS_KEY_UP: pan_y -= 48; stale = dirty = true; break;
    case GEMOS_KEY_DOWN: pan_y += 48; stale = dirty = true; break;
    case GEMOS_KEY_ESC: say("", false); break;
    }
    break;
  case GEMOS_WINDOW_RESIZE: width = x; height = y; stale = dirty = true; break;
  case GEMOS_WINDOW_LEFT_PRESS: {
    ui_box_t g = ground();
    if (!image.pixels) { if (y > TOP) open_sheet(); break; }
    if (ui_in(edit_box(), x, y)) { /* in Paint */
      if (gemos_syscall2(SYS_open_path_as, (uintptr_t)path, GEMOS_OPEN_PAINT) < 0) say(T("That did not work"), true);
      break;
    }
    bool tool = false;
    for (unsigned i = 0; i < TOOLS; ++i) if (ui_in(tool_box(i), x, y)) { act(i); tool = true; break; }
    dragging = !tool && !ui_in(pill(), x, y) && ui_in(g, x, y);
    last_x = x;
    last_y = y;
    break;
  }
  case GEMOS_WINDOW_POINTER_MOVE:
    if (!dragging || (x == last_x && y == last_y)) break;
    pan_x -= x - last_x;
    pan_y -= y - last_y;
    last_x = x;
    last_y = y;
    stale = dirty = true;
    break;
  case GEMOS_WINDOW_LEFT_RELEASE: dragging = false; break;
  case GEMOS_WINDOW_ANSWER: {
    char chosen[128];
    if (event->key_code == 1 && ui_answer(window, chosen) == GEMOS_OK) load(chosen);
    break;
  }
  case GEMOS_WINDOW_MENU_ACTION: if (event->key_code == 'o') open_sheet(); else wallpaper(); break;
  default: break;
  }
  return true;
}

int main(int argc, char **argv) {
  if (argc > 1 && !strcmp(argv[0], GEMOS_WALLPAPER_WORKER)) return apply_wallpaper(argv[1], true);
  if (argc > 1 && !strcmp(argv[0], GEMOS_WALLPAPER_SETTER)) return apply_wallpaper(argv[1], false);
  static const gemos_window_menu_t commands = {.count = 2, .items = {
      {'o', T("Open")}, {'w', T("Set as wallpaper")}}};
  window = ui_open(T("Photos"), WIDTH, HEIGHT, GEMOS_ICON_PHOTOS);
  if (window < 0) return 1;
  (void)ui_actions(window, &commands);
  render();
  if (argc > 1 && argv[1][0]) load(argv[1]);
  report("[PHOTOS] Ready\n");
  for (;;) {
    if (image.pixels && stale) scale();
    stale = false;
    if (dirty) { render(); dirty = false; }
    gemos_console_event_t event;
    int32_t ready = gemos_console_wait_event(window, &event, GEMOS_WAIT_FOREVER);
    while (ready == 1) {
      if (!handle(&event)) return 0;
      ready = gemos_console_poll_event(window, &event);
    }
    if (ready < 0) return 2;
  }
}
