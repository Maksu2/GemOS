#include <gemos/utf8.h>
#include <gemos/bmp.h>
#include <gemos/image.h>
#include <gemos/fs_abi.h>
#include <gemos/paths.h>
#include <gemos/window_abi.h>
#include "../common/malloc.h"
#include <stdbool.h>
#include <string.h>

enum {
  WIDTH = 620, HEIGHT = 468,
  VIEW_X = 12, VIEW_Y = 110, VIEW_W = 596, VIEW_H = 322,
  FOOTER_Y = 438,
};
enum {
  PAPER = 0xf1efe8, SHADE = 0xe7e4dc, BORDER = 0xb8b1a5, INK = 0x191a1b,
  MUTED = 0x595751, ACCENT = 0xa9452d, SELECTED = 0xeaded3, WHITE = 0xffffff,
};

typedef enum { BRUSH, ERASER, LINE, RECTANGLE, ELLIPSE, BUCKET } tool_t;
typedef enum { DIALOG_NONE, DIALOG_OPEN, DIALOG_SAVE, DIALOG_COLOR, DIALOG_DISCARD, DIALOG_OVERWRITE } dialog_t;
typedef enum { ACTION_NONE, ACTION_NEW, ACTION_OPEN, ACTION_QUIT } action_t;
typedef enum { FILE_NEW, FILE_OPEN, FILE_SAVE, FILE_SAVE_AS, FILE_UNDO } file_button_t;

static const char *const file_names[] = {"New", "Open", "Save", "Save As", "Undo"};
static const char *const tool_names[] = {"Brush", "Eraser", "Line", "Rectangle", "Ellipse", "Bucket"};
static const uint32_t palette[] = {
  0x191a1b, 0xffffff, 0x8e262a, 0xe4703c, 0xe8b753, 0x38834e,
  0x267c84, 0x285fb1, 0x7654a0, 0xcb6c96, 0x7d563d, 0x8b8b8b,
};
static const int32_t widths[] = {1, 3, 6, 12};

static struct {
  gemos_surface_t screen, image;
  uint32_t *undo;
  bool undo_dirty;
  int32_t window;
  tool_t tool;
  uint32_t color;
  unsigned width_index;
  gemos_point_t origin; /* document coordinate at the viewport's upper left */
  gemos_point_t start, last;
  bool dragging, dirty, done, imported;
  dialog_t dialog;
  action_t pending;
  char path[GEMOS_PATH_BYTES];
  char input[GEMOS_PATH_BYTES];
  char pending_save[GEMOS_PATH_BYTES];
  bool input_selected;
  size_t input_length;
  const char *status;
} paint;

static int32_t min(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t max(int32_t a, int32_t b) { return a > b ? a : b; }

static gemos_canvas_rect_t whole(const gemos_surface_t *s) {
  return (gemos_canvas_rect_t){0, 0, s->width, s->height};
}
static bool contains(gemos_canvas_rect_t r, gemos_point_t p) {
  return p.x >= r.x && p.x < r.x + r.w && p.y >= r.y && p.y < r.y + r.h;
}
static gemos_canvas_rect_t between(gemos_point_t a, gemos_point_t b, int32_t pad) {
  int32_t x = min(a.x, b.x), y = min(a.y, b.y);
  return (gemos_canvas_rect_t){x - pad, y - pad, max(a.x, b.x) - x + 1 + 2 * pad,
                              max(a.y, b.y) - y + 1 + 2 * pad};
}
static gemos_canvas_rect_t join(gemos_canvas_rect_t a, gemos_canvas_rect_t b) {
  return between((gemos_point_t){min(a.x, b.x), min(a.y, b.y)},
                 (gemos_point_t){max(a.x + a.w, b.x + b.w) - 1,
                                 max(a.y + a.h, b.y + b.h) - 1}, 0);
}
static gemos_canvas_rect_t intersection(gemos_canvas_rect_t a, gemos_canvas_rect_t b) {
  int32_t x = max(a.x, b.x), y = max(a.y, b.y);
  return (gemos_canvas_rect_t){x, y, max(0, min(a.x + a.w, b.x + b.w) - x),
                              max(0, min(a.y + a.h, b.y + b.h) - y)};
}

static void present(gemos_canvas_rect_t dirty) {
  if (gemos_canvas_present(paint.window, &paint.screen, dirty) != GEMOS_OK)
    gemos_exit(2);
}

static void text_at(int32_t x, int32_t y, int32_t width, const char *label, uint32_t color) {
  gemos_surface_t clip = {paint.screen.pixels + y * WIDTH + x, width,
                          min(20, HEIGHT - y), WIDTH};
  (void)gemos_draw_text(&clip, (gemos_point_t){0, 0}, label, 13, color);
}

static void button(gemos_canvas_rect_t box, const char *label, bool active) {
  gemos_draw_fill(&paint.screen, box, active ? SELECTED : SHADE);
  gemos_draw_rect(&paint.screen, box, 1, active ? ACCENT : BORDER);
  text_at(box.x + 7, box.y + 4, box.w - 12, label, INK);
}

static gemos_canvas_rect_t file_box(unsigned i) {
  return (gemos_canvas_rect_t){12 + (int32_t)i * 79, 7, 72, 26};
}
static gemos_canvas_rect_t tool_box(unsigned i) {
  return (gemos_canvas_rect_t){12 + (int32_t)i * 95, 41, 89, 26};
}
static gemos_canvas_rect_t swatch_box(unsigned i) {
  return (gemos_canvas_rect_t){12 + (int32_t)i * 22, 76, 19, 23};
}
static gemos_canvas_rect_t stroke_box(unsigned i) {
  return (gemos_canvas_rect_t){454 + (int32_t)i * 38, 76, 32, 23};
}
static const gemos_canvas_rect_t custom_box = {284, 76, 90, 23};
static const gemos_canvas_rect_t view_box = {VIEW_X, VIEW_Y, VIEW_W, VIEW_H};

static void render_toolbar(void) {
  gemos_canvas_rect_t area = {0, 0, WIDTH, VIEW_Y - 2};
  gemos_draw_fill(&paint.screen, area, PAPER);
  gemos_draw_fill(&paint.screen, (gemos_canvas_rect_t){0, 36, WIDTH, 1}, BORDER);

  for (unsigned i = 0; i < sizeof(file_names) / sizeof(*file_names); ++i)
    button(file_box(i), file_names[i], false);
  text_at(424, 12, 182, paint.path[0] ? paint.path : "Untitled BMP", MUTED);
  for (unsigned i = 0; i < sizeof(tool_names) / sizeof(*tool_names); ++i)
    button(tool_box(i), tool_names[i], i == (unsigned)paint.tool);
  for (unsigned i = 0; i < sizeof(palette) / sizeof(*palette); ++i) {
    gemos_canvas_rect_t box = swatch_box(i);
    gemos_draw_fill(&paint.screen, box, palette[i]);
    gemos_draw_rect(&paint.screen, box, paint.color == palette[i] ? 2 : 1,
                    paint.color == palette[i] ? ACCENT : BORDER);
  }
  button(custom_box, "Custom", false);
  gemos_draw_fill(&paint.screen, (gemos_canvas_rect_t){353, 81, 15, 13}, paint.color);
  text_at(389, 79, 62, "Stroke", MUTED);
  for (unsigned i = 0; i < sizeof(widths) / sizeof(*widths); ++i) {
    gemos_canvas_rect_t box = stroke_box(i);
    gemos_draw_fill(&paint.screen, box, i == paint.width_index ? SELECTED : SHADE);
    gemos_draw_rect(&paint.screen, box, 1, i == paint.width_index ? ACCENT : BORDER);
    int32_t w = widths[i];
    gemos_draw_fill(&paint.screen, (gemos_canvas_rect_t){
        box.x + 8, box.y + (box.h - w) / 2, box.w - 16, w}, INK);
  }
  present(area);
}

static const gemos_canvas_rect_t yes_box = {450, FOOTER_Y + 2, 75, 25};
static const gemos_canvas_rect_t no_box = {532, FOOTER_Y + 2, 76, 25};

static void render_footer(void) {
  gemos_canvas_rect_t area = {0, FOOTER_Y, WIDTH, HEIGHT - FOOTER_Y};
  gemos_draw_fill(&paint.screen, area, PAPER);
  gemos_draw_fill(&paint.screen, (gemos_canvas_rect_t){0, FOOTER_Y, WIDTH, 1}, BORDER);
  const char *label = NULL;
  switch (paint.dialog) {
  case DIALOG_OPEN: label = "Open image"; break;
  case DIALOG_SAVE: label = "Save image"; break;
  case DIALOG_COLOR: label = "Color (RRGGBB)"; break;
  case DIALOG_DISCARD:
  case DIALOG_OVERWRITE:
    text_at(12, FOOTER_Y + 7, 420,
        paint.dialog == DIALOG_DISCARD ? "Discard unsaved changes?" : "Replace the existing file?", ACCENT);
    button(yes_box, paint.dialog == DIALOG_DISCARD ? "Discard" : "Replace", true);
    button(no_box, "Cancel", false);
    break;
  case DIALOG_NONE:
    text_at(12, FOOTER_Y + 7, 592,
        paint.status ? paint.status :
        paint.dirty ? "Unsaved changes   |   Ctrl+S saves   |   Arrows pan" :
                      "Ctrl+O opens an image   |   Ctrl+Z undoes   |   Arrows pan", MUTED);
    break;
  }
  if (label) {
    text_at(12, FOOTER_Y + 7, 105, label, INK);
    gemos_canvas_rect_t input = {119, FOOTER_Y + 3, 322, 23};
    gemos_draw_fill(&paint.screen, input, paint.input_selected ? SELECTED : WHITE);
    gemos_draw_rect(&paint.screen, input, 1, ACCENT);
    const char *tail = paint.input;
    size_t cells = gemos_utf8_count(tail, paint.input_length);
    while (cells > 43) {
      (void)gemos_utf8_znext(&tail);
      --cells;
    }
    text_at(124, FOOTER_Y + 6, 309, tail, INK);
    button(yes_box, "OK", true);
    button(no_box, "Cancel", false);
  }
  present(area);
}

static void status(const char *message) {
  paint.status = message;
  render_footer();
}

static gemos_surface_t view_surface(void) {
  return (gemos_surface_t){paint.screen.pixels + VIEW_Y * WIDTH + VIEW_X,
      min(VIEW_W, paint.image.width - paint.origin.x),
      min(VIEW_H, paint.image.height - paint.origin.y), WIDTH};
}

static void shape(const gemos_surface_t *s, gemos_point_t a, gemos_point_t b) {
  int32_t width = widths[paint.width_index];
  switch (paint.tool) {
  case RECTANGLE: gemos_draw_rect(s, between(a, b, 0), width, paint.color); break;
  case ELLIPSE: gemos_draw_ellipse(s, a, b, width, paint.color); break;
  default: gemos_draw_line(s, a, b, width, paint.tool == ERASER ? WHITE : paint.color); break;
  }
}

static void render_region(gemos_canvas_rect_t dirty, bool preview) {
  gemos_surface_t view = view_surface();
  gemos_canvas_rect_t visible = {paint.origin.x, paint.origin.y, view.width, view.height};
  dirty = intersection(dirty, visible);
  if (!dirty.w || !dirty.h) return;
  gemos_point_t at = {dirty.x - paint.origin.x, dirty.y - paint.origin.y};
  gemos_draw_blit(&view, at, &paint.image, dirty);
  if (preview) {
    gemos_point_t a = {paint.start.x - paint.origin.x, paint.start.y - paint.origin.y};
    gemos_point_t b = {paint.last.x - paint.origin.x, paint.last.y - paint.origin.y};
    shape(&view, a, b);
  }
  present((gemos_canvas_rect_t){VIEW_X + at.x, VIEW_Y + at.y, dirty.w, dirty.h});
}

static void render_view(void) {
  gemos_draw_rect(&paint.screen, (gemos_canvas_rect_t){
      VIEW_X - 1, VIEW_Y - 1, VIEW_W + 2, VIEW_H + 2}, 1, BORDER);
  gemos_draw_fill(&paint.screen, view_box, SHADE);
  gemos_surface_t view = view_surface();
  gemos_draw_blit(&view, (gemos_point_t){0, 0}, &paint.image,
      (gemos_canvas_rect_t){paint.origin.x, paint.origin.y, view.width, view.height});
  present((gemos_canvas_rect_t){VIEW_X - 1, VIEW_Y - 1, VIEW_W + 2, VIEW_H + 2});
}

static void replace_image(gemos_surface_t replacement, const char *path) {
  free(paint.image.pixels);
  free(paint.undo);
  paint.undo = NULL;
  paint.image = replacement;
  paint.origin = (gemos_point_t){0};
  paint.dirty = false;
  paint.imported = false;
  strcpy(paint.path, path);
}

static bool blank_image(void) {
  uint32_t *pixels = malloc((size_t)VIEW_W * VIEW_H * sizeof(*pixels));
  if (!pixels) return false;
  gemos_surface_t blank = {pixels, VIEW_W, VIEW_H, VIEW_W};
  gemos_draw_fill(&blank, whole(&blank), WHITE);
  replace_image(blank, "");
  return true;
}

static void log_line(const char *line) { (void)gemos_debug_write(line, strlen(line)); }

static bool open_image(const char *path) {
  gemos_surface_t loaded;
  int32_t result = gemos_image_open(path, GEMOS_CANVAS_MAX_WIDTH, GEMOS_CANVAS_MAX_HEIGHT, &loaded);
  if (result != GEMOS_OK) {
    if (result == GEMOS_ERR_NOENT) status("Could not find that image.");
    else if (result == GEMOS_ERR_TOO_BIG) status("Image exceeds the decoding limit.");
    else if (result == GEMOS_ERR_FORMAT) status("Use a 24-bit BMP, PNG or baseline JPEG.");
    else status("Could not read or allocate the image.");
    log_line("[PAINT] Open refused\n");
    return false;
  }
  replace_image(loaded, path);
  paint.imported = !gemos_image_suffix(path, ".bmp");
  render_toolbar();
  render_view();
  status("Image opened.");
  log_line(gemos_image_suffix(path, ".bmp") ? "[PAINT] Opened BMP\n" : "[PAINT] Opened image\n");
  return true;
}

static bool save_image(const char *path) {
  uint8_t *encoded;
  size_t length;
  bool png = gemos_image_suffix(path, ".png");
  int result = png ? gemos_png_encode(&paint.image, &encoded, &length) :
                     gemos_bmp_encode(&paint.image, &encoded, &length);
  if (result != GEMOS_OK) {
    status("Not enough memory to encode the image.");
    return false;
  }
  int32_t wrote = gemos_file_write(path, (const char *)encoded, length);
  free(encoded);
  if (wrote != (int32_t)length) {
    status("Could not save the image. Check the path and free space.");
    return false;
  }
  if (path != paint.path) strcpy(paint.path, path);
  paint.dirty = false;
  paint.undo_dirty = true;
  paint.imported = false;
  render_toolbar();
  status(png ? "PNG saved." : "BMP saved.");
  log_line(png ? "[PAINT] Saved PNG\n" : "[PAINT] Saved BMP\n");
  return true;
}

static bool image_path(char out[GEMOS_PATH_BYTES], const char *input, bool save) {
  size_t len = strlen(input);
  if (!len) return false;
  const char *prefix = input[0] == '/' ? "" : GEMOS_HOME_PATH "/";
  size_t prefix_len = strlen(prefix);
  const char *leaf = strrchr(input, '/');
  const char *ext = strrchr(leaf ? leaf + 1 : input, '.');
  if (ext && !gemos_image_suffix(input, ".bmp") && !gemos_image_suffix(input, ".png") &&
      (save || (!gemos_image_suffix(input, ".jpg") && !gemos_image_suffix(input, ".jpeg"))))
    return false;
  if (len + prefix_len + (ext ? 0U : 4U) >= GEMOS_PATH_BYTES) return false;
  strcpy(out, prefix);
  strcpy(out + prefix_len, input);
  if (!ext) strcpy(out + prefix_len + len, ".bmp");
  return true;
}

static void start_dialog(dialog_t dialog, const char *seed) {
  paint.dialog = dialog;
  paint.input_length = strlen(seed);
  paint.input_selected = false;
  strcpy(paint.input, seed);
  render_footer();
}

static void act(action_t action) {
  if (action == ACTION_QUIT) {
    paint.done = true;
  } else if (action == ACTION_OPEN) {
    start_dialog(DIALOG_OPEN, "");
  } else if (action == ACTION_NEW) {
    if (!blank_image()) { status("Not enough memory for a new canvas."); return; }
    render_toolbar();
    render_view();
    status("New canvas.");
  }
}

static void request(action_t action) {
  if (paint.dirty) {
    paint.pending = action;
    start_dialog(DIALOG_DISCARD, "");
  } else {
    act(action);
  }
}

static void accept_dialog(void) {
  dialog_t dialog = paint.dialog;
  paint.dialog = DIALOG_NONE;
  if (dialog == DIALOG_DISCARD) {
    act(paint.pending);
    return;
  }
  if (dialog == DIALOG_OVERWRITE) {
    (void)save_image(paint.pending_save);
    return;
  }
  if (dialog == DIALOG_COLOR) {
    uint32_t value = 0;
    if (paint.input_length != 6) { status("Enter six hexadecimal digits, for example 40A080."); return; }
    for (size_t i = 0; i < 6; ++i) {
      unsigned c = (uint8_t)paint.input[i];
      if (c >= '0' && c <= '9') value = value * 16U + c - '0';
      else if ((c | 32U) >= 'a' && (c | 32U) <= 'f')
        value = value * 16U + (c | 32U) - 'a' + 10U;
      else { status("Enter six hexadecimal digits."); return; }
    }
    paint.color = value;
    render_toolbar();
    status("Custom color selected.");
    return;
  }
  char path[GEMOS_PATH_BYTES];
  if (!image_path(path, paint.input, dialog == DIALOG_SAVE)) {
    status(dialog == DIALOG_SAVE ? "Use a .png or .bmp path." : "Use a .png, .jpg or .bmp path.");
    return;
  }
  if (dialog == DIALOG_OPEN) (void)open_image(path);
  else if (dialog == DIALOG_SAVE) {
    gemos_file_info_t info;
    if ((paint.imported || strcmp(path, paint.path) != 0) &&
        gemos_file_info(path, &info) == GEMOS_OK) {
      if (info.type != GEMOS_FILE) { status("That path is a folder."); return; }
      strcpy(paint.pending_save, path);
      start_dialog(DIALOG_OVERWRITE, "");
    } else {
      (void)save_image(path);
    }
  }
}

static void cancel_dialog(void) {
  paint.dialog = DIALOG_NONE;
  render_footer();
}

static uint32_t *snapshot(void) {
  size_t bytes = (size_t)paint.image.width * paint.image.height * sizeof(uint32_t);
  uint32_t *copy = malloc(bytes);
  if (copy) memcpy(copy, paint.image.pixels, bytes);
  else status("Not enough memory for undo.");
  return copy;
}

static void record_edit(uint32_t *before) {
  free(paint.undo);
  paint.undo = before;
  paint.undo_dirty = paint.dirty;
  paint.dirty = true;
  paint.status = NULL;
  render_footer();
}

static void undo(void) {
  if (!paint.undo) { status("Nothing to undo."); return; }
  free(paint.image.pixels);
  paint.image.pixels = paint.undo;
  paint.undo = NULL;
  paint.dirty = paint.undo_dirty;
  render_view();
  status("Undo complete.");
  log_line("[PAINT] Undo\n");
}

static void save_dialog(void) {
  if (gemos_image_suffix(paint.path, ".jpg") || gemos_image_suffix(paint.path, ".jpeg")) {
    char suggested[GEMOS_PATH_BYTES];
    strcpy(suggested, paint.path);
    strcpy(strrchr(suggested, '.'), ".png");
    start_dialog(DIALOG_SAVE, suggested);
  } else {
    start_dialog(DIALOG_SAVE, paint.path);
  }
}

static void file_action(file_button_t item) {
  switch (item) {
  case FILE_NEW: request(ACTION_NEW); break;
  case FILE_OPEN: request(ACTION_OPEN); break;
  case FILE_SAVE:
    if (!paint.imported && (gemos_image_suffix(paint.path, ".bmp") ||
                            gemos_image_suffix(paint.path, ".png")))
      (void)save_image(paint.path);
    else save_dialog();
    break;
  case FILE_SAVE_AS: save_dialog(); break;
  case FILE_UNDO: undo(); break;
  }
}

static gemos_point_t image_point(gemos_point_t pointer) {
  gemos_surface_t view = view_surface();
  return (gemos_point_t){
      paint.origin.x + min(view.width - 1, max(0, pointer.x - VIEW_X)),
      paint.origin.y + min(view.height - 1, max(0, pointer.y - VIEW_Y))};
}

static void mouse_down(gemos_point_t pointer) {
  if (paint.dialog != DIALOG_NONE) {
    if (contains(yes_box, pointer)) accept_dialog();
    else if (contains(no_box, pointer)) cancel_dialog();
    return;
  }
  for (unsigned i = 0; i < sizeof(file_names) / sizeof(*file_names); ++i) {
    if (contains(file_box(i), pointer)) { file_action((file_button_t)i); return; }
  }
  for (unsigned i = 0; i < sizeof(tool_names) / sizeof(*tool_names); ++i) {
    if (contains(tool_box(i), pointer)) { paint.tool = (tool_t)i; render_toolbar(); return; }
  }
  for (unsigned i = 0; i < sizeof(palette) / sizeof(*palette); ++i) {
    if (contains(swatch_box(i), pointer)) { paint.color = palette[i]; render_toolbar(); return; }
  }
  for (unsigned i = 0; i < sizeof(widths) / sizeof(*widths); ++i) {
    if (contains(stroke_box(i), pointer)) { paint.width_index = i; render_toolbar(); return; }
  }
  if (contains(custom_box, pointer)) { start_dialog(DIALOG_COLOR, ""); return; }
  gemos_surface_t view = view_surface();
  if (!contains((gemos_canvas_rect_t){VIEW_X, VIEW_Y, view.width, view.height}, pointer)) return;

  gemos_point_t point = image_point(pointer);
  paint.start = paint.last = point;
  if (paint.tool == BUCKET) {
    if (paint.image.pixels[point.y * paint.image.stride + point.x] == paint.color) return;
    uint32_t *before = snapshot();
    if (!before) return;
    gemos_canvas_rect_t changed;
    if (gemos_draw_flood(&paint.image, point, paint.color, &changed) != GEMOS_OK) {
      free(before);
      status("Not enough memory for fill.");
      return;
    }
    record_edit(before);
    render_region(changed, false);
    return;
  }

  if (paint.tool == BRUSH || paint.tool == ERASER) {
    uint32_t *before = snapshot();
    if (!before) return;
    record_edit(before);
    shape(&paint.image, point, point);
    render_region(between(point, point, widths[paint.width_index]), false);
  }
  paint.dragging = true;
}

static void mouse_move(gemos_point_t pointer, bool release) {
  if (!paint.dragging) return;
  gemos_point_t point = image_point(pointer);
  gemos_point_t previous = paint.last;
  paint.last = point;
  if (release) paint.dragging = false;
  int32_t pad = widths[paint.width_index];
  if (paint.tool == BRUSH || paint.tool == ERASER) {
    if (point.x == previous.x && point.y == previous.y) return;
    shape(&paint.image, previous, point);
    render_region(between(previous, point, pad), false);
  } else {
    gemos_canvas_rect_t dirty = join(between(paint.start, previous, pad),
                                    between(paint.start, point, pad));
    if (release) {
      uint32_t *before = snapshot();
      if (before) {
        record_edit(before);
        shape(&paint.image, paint.start, point);
      }
    }
    render_region(dirty, !release);
  }
}

static void handle_key(uint32_t key, uint32_t modifiers) {
  if (paint.dragging) return;
  if (paint.dialog != DIALOG_NONE) {
    if (key == GEMOS_KEY_ESC) { cancel_dialog(); return; }
    if (key == GEMOS_KEY_ENTER) { accept_dialog(); return; }
    if (paint.dialog == DIALOG_DISCARD || paint.dialog == DIALOG_OVERWRITE) return;
    if ((modifiers & GEMOS_KEYMOD_CTRL) && (key | 32U) == 'a') {
      paint.input_selected = true;
      render_footer();
      return;
    }
    bool typing = !(modifiers & (GEMOS_KEYMOD_CTRL | GEMOS_KEYMOD_ALT)) &&
                  (paint.dialog == DIALOG_COLOR ? key >= 32 && key < 127
                                                : gemos_utf8_printable(key));
    if (paint.input_selected && (typing || key == GEMOS_KEY_BACKSPACE)) {
      paint.input_length = 0;
      paint.input[0] = '\0';
      paint.input_selected = false;
      if (key == GEMOS_KEY_BACKSPACE) { render_footer(); return; }
    }
    if (key == GEMOS_KEY_BACKSPACE && paint.input_length) {
      paint.input_length = gemos_utf8_prev(paint.input, paint.input_length);
      paint.input[paint.input_length] = '\0';
    } else if (typing) {
      char bytes[4];
      size_t n = gemos_utf8_encode(key, bytes);
      if (n && paint.input_length + n < sizeof(paint.input)) {
        memcpy(paint.input + paint.input_length, bytes, n);
        paint.input_length += n;
        paint.input[paint.input_length] = '\0';
      }
    }
    render_footer();
    return;
  }
  if (modifiers & GEMOS_KEYMOD_CTRL) {
    switch (key | 32U) {
    case 'n': file_action(FILE_NEW); return;
    case 'o': file_action(FILE_OPEN); return;
    case 's': file_action(modifiers & GEMOS_KEYMOD_SHIFT ? FILE_SAVE_AS : FILE_SAVE); return;
    case 'z': file_action(FILE_UNDO); return;
    }
  } else if (key >= '1' && key <= '6') {
    paint.tool = (tool_t)(key - '1');
    render_toolbar();
    return;
  }
  gemos_point_t old = paint.origin;
  switch (key) {
  case GEMOS_KEY_LEFT:  paint.origin.x = max(0, old.x - 32); break;
  case GEMOS_KEY_RIGHT: paint.origin.x = min(max(0, paint.image.width - VIEW_W), old.x + 32); break;
  case GEMOS_KEY_UP:    paint.origin.y = max(0, old.y - 32); break;
  case GEMOS_KEY_DOWN:  paint.origin.y = min(max(0, paint.image.height - VIEW_H), old.y + 32); break;
  default: return;
  }
  if (old.x != paint.origin.x || old.y != paint.origin.y) render_view();
}

int main(int argc, char **argv) {
  paint.screen = (gemos_surface_t){
      malloc((size_t)WIDTH * HEIGHT * sizeof(uint32_t)), WIDTH, HEIGHT, WIDTH};
  if (!paint.screen.pixels || !blank_image()) return 1;
  paint.color = palette[0];
  paint.window = gemos_canvas_open("Paint", WIDTH, HEIGHT,
                                   GEMOS_ICON_PAINT | GEMOS_CANVAS_FIXED_WINDOW | GEMOS_WINDOW_UNICODE);
  if (paint.window < 0) return 1;

  gemos_draw_fill(&paint.screen, whole(&paint.screen), PAPER);
  present(whole(&paint.screen));
  render_toolbar();
  render_view();
  render_footer();
  if (argc > 1) (void)open_image(argv[1]);
  log_line("[PAINT] Ready\n");
  while (!paint.done) {
    gemos_console_event_t event;
    int32_t ready = gemos_canvas_wait(paint.window, &event, GEMOS_WAIT_FOREVER);
    if (ready < 0) return 2;
    if (!ready) continue;
    gemos_point_t point = {(int32_t)event.key_code, (int32_t)event.character};
    switch (event.type) {
    case GEMOS_WINDOW_LEFT_PRESS: mouse_down(point); break;
    case GEMOS_WINDOW_POINTER_MOVE: mouse_move(point, false); break;
    case GEMOS_WINDOW_LEFT_RELEASE: mouse_move(point, true); break;
    case GEMOS_CONSOLE_EVENT_KEY: handle_key(event.character, event.modifiers); break;
    case GEMOS_CONSOLE_EVENT_CLOSE_REQUEST: request(ACTION_QUIT); break;
    }
  }
  return 0;
}
