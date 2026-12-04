#include <gemos/utf8.h>
#include <gemos/image.h>
#include <gemos/fs_abi.h>
#include <gemos/paths.h>
#include <gemos/wallpaper_abi.h>
#include "../common/malloc.h"
#include <string.h>

/* Fit the footer into the 480-pixel logical work area at 1920x1080. */
enum {
  WIDTH = 620, HEIGHT = 450, VIEW_X = 12, VIEW_Y = 41, VIEW_W = 596, VIEW_H = 376,
  FOOTER = 423, WALL_BUTTON_X = 482, WALL_BUTTON_W = 126,
};
enum { PAPER = 0xf1efe8, RULE = 0xb8b1a5, INK = 0x191a1b, ACCENT = 0xa9452d };
enum { OPEN, PREVIOUS, NEXT, FIT, SMALLER, LARGER, ROTATE };
static const char *const labels[] = {"Open", "Previous", "Next", "Fit", "Zoom -", "Zoom +", "Rotate"};

static struct {
  gemos_surface_t screen, image;
  char path[GEMOS_PATH_BYTES], input[GEMOS_PATH_BYTES];
  size_t typed;
  int32_t window, pan_x, pan_y;
  uint32_t rotation, zoom;
  bool prompt;
  const char *message;
} viewer;

static int32_t min(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t max(int32_t a, int32_t b) { return a > b ? a : b; }

static void submit(gemos_canvas_rect_t area) {
  if (gemos_canvas_present(viewer.window, &viewer.screen, area) != GEMOS_OK)
    gemos_exit(2);
}

static void text(int32_t x, int32_t y, int32_t room, const char *label, uint32_t color) {
  gemos_surface_t clip = {viewer.screen.pixels + y * WIDTH + x, room, 20, WIDTH};
  (void)gemos_draw_text(&clip, (gemos_point_t){0, 0}, label, 13, color);
}

static gemos_canvas_rect_t button(unsigned index) {
  return (gemos_canvas_rect_t){12 + 85 * (int32_t)index, 7, 80, 25};
}

static void chrome(void) {
  gemos_canvas_rect_t top = {0, 0, WIDTH, VIEW_Y - 1};
  gemos_canvas_rect_t footer = {0, FOOTER, WIDTH, HEIGHT - FOOTER};
  gemos_draw_fill(&viewer.screen, top, PAPER);
  gemos_draw_fill(&viewer.screen, footer, PAPER);
  for (unsigned i = 0; i < sizeof(labels) / sizeof(*labels); ++i) {
    gemos_canvas_rect_t box = button(i);
    gemos_draw_rect(&viewer.screen, box, 1, RULE);
    text(box.x + 9, box.y + 4, box.w - 16, labels[i], INK);
  }
  if (viewer.prompt) {
    text(12, FOOTER + 4, 90, "Open path", ACCENT);
    gemos_draw_rect(&viewer.screen, (gemos_canvas_rect_t){96, FOOTER + 1, 372, 23}, 1, RULE);
    const char *tail = viewer.input;
    size_t cells = gemos_utf8_count(tail, viewer.typed);
    while (cells > 55) {
      (void)gemos_utf8_znext(&tail);
      --cells;
    }
    text(102, FOOTER + 3, 360, tail, INK);
    text(474, FOOTER + 4, 133, "Enter / Esc", INK);
  } else {
    if (viewer.message) {
      text(12, FOOTER + 4, viewer.image.pixels ? 457 : 595, viewer.message, ACCENT);
    } else if (viewer.path[0]) {
      text(12, FOOTER + 4, 300, viewer.path, INK);
      text(318, FOOTER + 4, 156, "PgUp/PgDn | Arrows", INK);
    } else {
      text(12, FOOTER + 4, 596, "Open a picture from Files or enter its GemFS path.", INK);
    }
    if (viewer.image.pixels) {
      gemos_canvas_rect_t box = {WALL_BUTTON_X, FOOTER + 1, WALL_BUTTON_W, 25};
      gemos_draw_rect(&viewer.screen, box, 1, RULE);
      text(box.x + 9, box.y + 4, box.w - 16, "Set wallpaper", INK);
    }
  }
  submit(top);
  submit(footer);
}

static void draw_photo(void) {
  gemos_canvas_rect_t area = {VIEW_X, VIEW_Y, VIEW_W, VIEW_H};
  gemos_draw_fill(&viewer.screen, area, 0x262829);
  const gemos_surface_t *image = &viewer.image;
  if (image->pixels) {
    int32_t w = image->width, h = image->height;
    int32_t rw = viewer.rotation & 1U ? h : w;
    int32_t rh = viewer.rotation & 1U ? w : h;
    int32_t scale = viewer.zoom ? (1 << (15U + viewer.zoom)) :
        min(65536, min((VIEW_W << 16) / rw, (VIEW_H << 16) / rh));
    int32_t dw = max(1, rw * scale >> 16), dh = max(1, rh * scale >> 16);
    viewer.pan_x = min(max(0, dw - VIEW_W), max(0, viewer.pan_x));
    viewer.pan_y = min(max(0, dh - VIEW_H), max(0, viewer.pan_y));
    int32_t ox = dw <= VIEW_W ? (VIEW_W - dw) / 2 : -viewer.pan_x;
    int32_t oy = dh <= VIEW_H ? (VIEW_H - dh) / 2 : -viewer.pan_y;
    int32_t x0 = max(0, ox), x1 = min(VIEW_W, ox + dw);
    int32_t y0 = max(0, oy), y1 = min(VIEW_H, oy + dh);
    uint16_t x_map[VIEW_W];
    for (int32_t x = x0; x < x1; ++x) x_map[x] = (uint16_t)((x - ox) * rw / dw);
    for (int32_t y = y0; y < y1; ++y) {
      int32_t sy = (y - oy) * rh / dh;
      uint32_t *dst = viewer.screen.pixels + (VIEW_Y + y) * WIDTH + VIEW_X;
      for (int32_t x = x0; x < x1; ++x) {
        int32_t sx = x_map[x], ix, iy;
        switch (viewer.rotation) {
        case 1: ix = sy; iy = h - 1 - sx; break;
        case 2: ix = w - 1 - sx; iy = h - 1 - sy; break;
        case 3: ix = w - 1 - sy; iy = sx; break;
        default: ix = sx; iy = sy; break;
        }
        dst[x] = image->pixels[iy * image->stride + ix];
      }
    }
  }
  submit(area);
}

static bool supported(const char *path) {
  return gemos_image_suffix(path, ".png") || gemos_image_suffix(path, ".jpg") ||
         gemos_image_suffix(path, ".jpeg") || gemos_image_suffix(path, ".bmp");
}

static void report(const char *line) {
  (void)gemos_debug_write(line, strlen(line));
}

static int set_wallpaper(const char *path, const gemos_surface_t *image, bool restore) {
  gemos_wallpaper_t request = {image->pixels, image->width, image->height, image->stride,
                               path, restore};
  return gemos_syscall1(SYS_wallpaper, (uintptr_t)&request);
}

static void wallpaper_button(void) {
  int result = set_wallpaper(viewer.path, &viewer.image, false);
  viewer.message = result == GEMOS_OK ? "Wallpaper set and saved." :
      result == GEMOS_ERR_NOMEM ? "Not enough memory for the wallpaper." :
      result == GEMOS_ERR_NOENT ? "The source picture has moved or is missing." :
      result == GEMOS_ERR_BUSY ? "A wallpaper change is in progress." :
                                "Could not save wallpaper settings on GemFS.";
  chrome();
}

static int apply_wallpaper(const char *path, bool restore) {
  gemos_surface_t image;
  int result = gemos_image_open(path, GEMOS_CANVAS_MAX_WIDTH, GEMOS_CANVAS_MAX_HEIGHT, &image);
  if (result == GEMOS_OK) {
    result = set_wallpaper(path, &image, restore);
    free(image.pixels);
  }
  if (result != GEMOS_OK) report("[WALLPAPER] Image unavailable; using current background\n");
  return result == GEMOS_OK ? 0 : 1;
}

static void load(const char *path) {
  viewer.message = "Reading image...";
  chrome();
  gemos_surface_t image;
  int result = gemos_image_open(path, GEMOS_CANVAS_MAX_WIDTH, GEMOS_CANVAS_MAX_HEIGHT, &image);
  viewer.message = NULL;
  if (result != GEMOS_OK) {
    if (result == GEMOS_ERR_FORMAT) viewer.message = "Invalid or unsupported image.";
    else if (result == GEMOS_ERR_TOO_BIG) viewer.message = "Image exceeds the decoding limit.";
    else if (result == GEMOS_ERR_NOENT) viewer.message = "Image file was not found.";
    else viewer.message = "Could not read or allocate the image.";
    report("[PHOTOS] Open refused\n");
    chrome();
    return;
  }
  free(viewer.image.pixels);
  viewer.image = image;
  strcpy(viewer.path, path);
  viewer.rotation = viewer.zoom = 0;
  viewer.pan_x = viewer.pan_y = 0;
  draw_photo();
  chrome();
  report("[PHOTOS] Opened image\n");
}

static void neighbor(bool forward) {
  if (!viewer.path[0]) return;
  const char *base = strrchr(viewer.path, '/');
  if (!base) return;
  size_t length = (size_t)(base - viewer.path);
  ++base;
  char dir[GEMOS_PATH_BYTES], target[GEMOS_PATH_BYTES];
  size_t prefix = length + 1;
  memcpy(dir, viewer.path, prefix);
  dir[length ? length : 1] = 0;
  memcpy(target, viewer.path, prefix);
  char previous[GEMOS_NAME_BYTES] = {0};
  bool found = false;
  uint32_t first = 0;
  do {
    gemos_directory_page_t page;
    if (gemos_syscall3(SYS_directory_read, (uintptr_t)dir, first, (uintptr_t)&page) != GEMOS_OK)
      break;
    for (uint32_t i = 0; i < page.count; ++i) {
      const gemos_directory_entry_t *entry = &page.entries[i];
      const char *name = entry->name;
      if (entry->type != GEMOS_FILE || !supported(name)) continue;
      if (found || (!forward && !strcmp(name, base) && previous[0])) {
        if (!forward) name = previous;
        if (prefix + strlen(name) < sizeof(target)) {
          strcpy(target + prefix, name);
          load(target);
        }
        return;
      }
      if (!strcmp(name, base)) {
        if (!forward) goto no_neighbor;
        found = true;
      }
      strcpy(previous, name);
    }
    first += page.count;
    if (!page.count || first >= page.total) break;
  } while (true);
no_neighbor:
  viewer.message = forward ? "No next image in this folder." : "No previous image in this folder.";
  chrome();
}

static void open_path(void) {
  viewer.prompt = false;
  if (!viewer.input[0]) { chrome(); return; }
  char path[GEMOS_PATH_BYTES];
  const char *prefix = viewer.input[0] == '/' ? "" : GEMOS_HOME_PATH "/";
  if (strlen(prefix) + viewer.typed >= sizeof(path)) {
    viewer.message = "Image path is too long.";
    chrome();
    return;
  }
  strcpy(path, prefix);
  strcpy(path + strlen(prefix), viewer.input);
  load(path);
}

static void action(unsigned item) {
  viewer.message = NULL;
  switch (item) {
  case OPEN:
    viewer.prompt = true;
    viewer.typed = 0;
    viewer.input[0] = 0;
    chrome();
    return;
  case NEXT: neighbor(true); return;
  case PREVIOUS: neighbor(false); return;
  case ROTATE:
    viewer.rotation = (viewer.rotation + 1U) & 3U;
    report("[PHOTOS] Rotated\n");
    break;
  case FIT: viewer.zoom = 0; break;
  case LARGER:
    if (!viewer.zoom && viewer.image.width <= VIEW_W && viewer.image.height <= VIEW_H)
      viewer.zoom = 2;
    else if (viewer.zoom < 3) ++viewer.zoom;
    break;
  case SMALLER: if (viewer.zoom) --viewer.zoom; break;
  }
  viewer.pan_x = viewer.pan_y = 0;
  draw_photo();
  chrome();
}

static void key(uint32_t key, uint32_t modifiers) {
  if (viewer.prompt) {
    if (key == GEMOS_KEY_ENTER) { open_path(); return; }
    if (key == GEMOS_KEY_ESC) viewer.prompt = false;
    else if (key == GEMOS_KEY_BACKSPACE && viewer.typed) {
      viewer.typed = gemos_utf8_prev(viewer.input, viewer.typed);
      viewer.input[viewer.typed] = 0;
    } else if (!(modifiers & (GEMOS_KEYMOD_CTRL | GEMOS_KEYMOD_ALT)) && gemos_utf8_printable(key)) {
      char bytes[4];
      size_t n = gemos_utf8_encode(key, bytes);
      if (n && viewer.typed + n < sizeof(viewer.input)) {
        memcpy(viewer.input + viewer.typed, bytes, n);
        viewer.typed += n;
        viewer.input[viewer.typed] = 0;
      }
    }
    chrome();
    return;
  }
  switch (key) {
  case 'o': case 'O': action(OPEN); return;
  case GEMOS_KEY_PAGE_UP: action(PREVIOUS); return;
  case GEMOS_KEY_PAGE_DOWN: action(NEXT); return;
  case 'r': case 'R': action(ROTATE); return;
  case '0': action(FIT); return;
  case '+': case '=': action(LARGER); return;
  case '-': action(SMALLER); return;
  case GEMOS_KEY_LEFT: viewer.pan_x -= 32; break;
  case GEMOS_KEY_RIGHT: viewer.pan_x += 32; break;
  case GEMOS_KEY_UP: viewer.pan_y -= 32; break;
  case GEMOS_KEY_DOWN: viewer.pan_y += 32; break;
  default: return;
  }
  draw_photo();
}

int main(int argc, char **argv) {
  if (argc > 1 && !strcmp(argv[0], GEMOS_WALLPAPER_WORKER)) {
    return apply_wallpaper(argv[1], true);
  }
  if (argc > 1 && !strcmp(argv[0], GEMOS_WALLPAPER_SETTER)) {
    return apply_wallpaper(argv[1], false);
  }
  viewer.screen = (gemos_surface_t){malloc((size_t)WIDTH * HEIGHT * 4), WIDTH, HEIGHT, WIDTH};
  if (!viewer.screen.pixels) return 1;
  viewer.window = gemos_canvas_open("Photos", WIDTH, HEIGHT,
                                   GEMOS_CANVAS_FIXED_WINDOW | GEMOS_ICON_PAINT | GEMOS_WINDOW_UNICODE);
  if (viewer.window < 0) return 1;
  gemos_canvas_rect_t all = {0, 0, WIDTH, HEIGHT};
  gemos_draw_fill(&viewer.screen, all, PAPER);
  submit(all);
  draw_photo();
  chrome();
  if (argc > 1) load(argv[1]);
  report("[PHOTOS] Ready\n");
  for (;;) {
    gemos_console_event_t event;
    int32_t result = gemos_canvas_wait(viewer.window, &event, GEMOS_WAIT_FOREVER);
    if (result < 0) return 2;
    if (!result) continue;
    if (event.type == GEMOS_CONSOLE_EVENT_CLOSE_REQUEST) return 0;
    if (event.type == GEMOS_CONSOLE_EVENT_KEY) key(event.character, event.modifiers);
    if (event.type != GEMOS_WINDOW_LEFT_PRESS || viewer.prompt) continue;
    int32_t x = (int32_t)event.key_code, y = (int32_t)event.character;
    if (viewer.image.pixels && x >= WALL_BUTTON_X && x < WALL_BUTTON_X + WALL_BUTTON_W &&
        y >= FOOTER + 1 && y < FOOTER + 26) {
      wallpaper_button();
      continue;
    }
    for (unsigned i = 0; i < sizeof(labels) / sizeof(*labels); ++i) {
      gemos_canvas_rect_t box = button(i);
      if (x >= box.x && x < box.x + box.w && y >= box.y && y < box.y + box.h) {
        action(i);
        break;
      }
    }
  }
}
