/* Speed probe for the GemOS 2.0 look (docs/design): draws two windows with
 * soft shadows and baked letters, times each part on this computer, and then
 * lets the small window be dragged with the mouse. Runs on GemOS 1.0 and
 * newer as a package of its own (make probe). */
#include <gemos/canvas.h>
#include "../common/malloc.h"
#include <stdbool.h>
#include <string.h>
#include "probe_font.h"

enum {
  WIDTH = 746, HEIGHT = 462,
  BAR = 40, ROW = 27, ROUND = 12, SHADOW = 32, DROP = 12, SHADOW_ALPHA = 123,
  HOME_X = 494, HOME_Y = 222, /* where the small window starts, beside the results */
  MIN_MS = 300, DRAG_MS = 4000, TESTS = 8,
};
enum {
  TOP = 0x0f7c61, BOTTOM = 0x064a3a, TINT = 0x0b7a5e, SHADE = 0x021510,
  INK = 0x12231f, DIM = 0x525f61, EDGE = 0xe0e4e3, PAPER = 0xffffff, SIDE = 0xeef2f1,
};

typedef struct { int32_t x0, y0, x1, y1; } box_t;
typedef struct { int32_t x, y, w, h; uint8_t *shadow; } win_t;

static gemos_surface_t screen;
static box_t clip;
static int32_t window;
static win_t back = {28, 18, 452, 400, NULL}, front = {HOME_X, HOME_Y, 232, 196, NULL};
static uint8_t corner[ROUND][ROUND];
static bool shadows = true;
static uint32_t results[TESTS]; /* hundredths of a millisecond; the last two: steps in 10 s */
static int measured;

static int32_t min(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t max(int32_t a, int32_t b) { return a > b ? a : b; }
static int32_t size(int32_t v) { return v < 0 ? -v : v; }

static int32_t root(uint32_t v) {
  uint32_t r = 0, bit = 1U << 30;
  while (bit > v) bit >>= 2;
  for (; bit; bit >>= 2) {
    if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
    else r >>= 1;
  }
  return (int32_t)r;
}

/* ---- pixels ---- */

static inline uint32_t blend(uint32_t under, uint32_t over, uint32_t a) { /* a: 0..256 */
  uint32_t b = 256U - a;
  uint32_t rb = ((under & 0xff00ffU) * b + (over & 0xff00ffU) * a) >> 8 & 0xff00ffU;
  uint32_t g = ((under & 0xff00U) * b + (over & 0xff00U) * a) >> 8 & 0xff00U;
  return rb | g;
}

static void fill(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
  int32_t x0 = max(x, clip.x0), x1 = min(x + w, clip.x1);
  int32_t y1 = min(y + h, clip.y1);
  for (y = max(y, clip.y0); y < y1; ++y) {
    uint32_t *row = screen.pixels + y * WIDTH;
    for (int32_t i = x0; i < x1; ++i) row[i] = color;
  }
}

static void dot(int32_t x, int32_t y, uint32_t color, uint32_t a) {
  if (x < clip.x0 || x >= clip.x1 || y < clip.y0 || y >= clip.y1) return;
  uint32_t *pixel = screen.pixels + y * WIDTH + x;
  *pixel = blend(*pixel, color, a);
}

/* One run of colours from top to bottom, the steps between them scattered. */
static void ground(void) {
  static const uint8_t order[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
  for (int32_t y = clip.y0; y < clip.y1; ++y) {
    uint32_t tone[4];
    for (int i = 0; i < 4; ++i) {
      int32_t scatter = order[(y & 3) * 4 + i] * 16 + 8;
      uint32_t color = 0;
      for (int shift = 16; shift >= 0; shift -= 8) {
        int32_t a = TOP >> shift & 255, b = BOTTOM >> shift & 255;
        color |= (uint32_t)((a * 256 + (b - a) * 256 * y / HEIGHT + scatter) >> 8) << shift;
      }
      tone[i] = color;
    }
    uint32_t *row = screen.pixels + y * WIDTH;
    for (int32_t x = clip.x0; x < clip.x1; ++x) row[x] = tone[x & 3];
  }
}

/* Distance to a rounded box in 1/16 px, below zero inside. */
static int32_t distance(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r) {
  int32_t u = size(x * 16 + 8 - w * 8) - w * 8 + r * 16;
  int32_t v = size(y * 16 + 8 - h * 8) - h * 8 + r * 16;
  int32_t a = max(u, 0), b = max(v, 0);
  return root((uint32_t)(a * a + b * b)) + min(max(u, v), 0) - r * 16;
}

static bool make_shadow(win_t *win) {
  int32_t w = win->w + 2 * SHADOW, h = win->h + 2 * SHADOW;
  free(win->shadow);
  win->shadow = malloc((size_t)w * h);
  if (!win->shadow) return false;
  for (int32_t y = 0; y < h; ++y) {
    for (int32_t x = 0; x < w; ++x) {
      int32_t px = x - SHADOW, py = y - SHADOW + DROP, a = 0;
      int32_t d = distance(px, y - SHADOW, win->w, win->h, ROUND);
      bool covered = py >= ROUND && py < win->h - ROUND && px >= 0 && px < win->w;
      if (!covered && d < SHADOW * 16) {
        int32_t f = min(256, (SHADOW * 16 - d) * 256 / (2 * SHADOW * 16));
        a = (f * f >> 8) * (768 - 2 * f) >> 8;
        a = a * SHADOW_ALPHA >> 8;
      }
      win->shadow[y * w + x] = (uint8_t)a;
    }
  }
  return true;
}

static void shadow_span(const win_t *win, int32_t x, int32_t y, int32_t from, int32_t to) {
  const uint8_t *mask = win->shadow + y * (win->w + 2 * SHADOW);
  uint32_t *row = screen.pixels + (win->y + DROP - SHADOW + y) * WIDTH + x;
  for (int32_t i = max(from, clip.x0 - x); i < min(to, clip.x1 - x); ++i)
    if (mask[i]) row[i] = blend(row[i], SHADE, mask[i]);
}

static void shadow(const win_t *win) {
  int32_t x = win->x - SHADOW, y = win->y + DROP - SHADOW;
  int32_t w = win->w + 2 * SHADOW, h = win->h + 2 * SHADOW;
  for (int32_t j = max(0, clip.y0 - y); j < min(h, clip.y1 - y); ++j) {
    int32_t under = j - SHADOW + DROP; /* this row in the window itself */
    if (under >= ROUND && under < win->h - ROUND) {
      shadow_span(win, x, j, 0, SHADOW);
      shadow_span(win, x, j, w - SHADOW, w);
    } else shadow_span(win, x, j, 0, w);
  }
}

static void rounded(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
  for (int32_t j = 0; j < ROUND; ++j) {
    for (int32_t i = 0; i < ROUND; ++i) {
      uint32_t a = corner[j][i];
      a += a >> 7;
      dot(x + i, y + j, color, a);
      dot(x + w - 1 - i, y + j, color, a);
      dot(x + i, y + h - 1 - j, color, a);
      dot(x + w - 1 - i, y + h - 1 - j, color, a);
    }
  }
  fill(x + ROUND, y, w - 2 * ROUND, ROUND, color);
  fill(x + ROUND, y + h - ROUND, w - 2 * ROUND, ROUND, color);
  fill(x, y + ROUND, w, h - 2 * ROUND, color);
}

/* ---- letters ---- */

static unsigned find(const uint16_t *list, unsigned count, unsigned value) {
  unsigned low = 0, high = count;
  while (low < high) {
    unsigned middle = (low + high) / 2;
    if (list[middle] < value) low = middle + 1;
    else high = middle;
  }
  return low < count && list[low] == value ? low : count;
}

static void cell(const baked_font_t *font, const baked_cell_t *c, int32_t x, int32_t y,
                 uint32_t color) {
  const uint8_t *data = font->data + c->at;
  int32_t pitch = (c->width + 1) / 2;
  x += c->left;
  y -= c->top;
  int32_t from = max(0, clip.x0 - x), to = min(c->width, clip.x1 - x);
  for (int32_t j = max(0, clip.y0 - y); j < min(c->height, clip.y1 - y); ++j) {
    const uint8_t *line = data + j * pitch;
    uint32_t *row = screen.pixels + (y + j) * WIDTH + x;
    for (int32_t i = from; i < to; ++i) {
      uint32_t a = i & 1 ? line[i >> 1] & 15U : line[i >> 1] >> 4;
      if (a == 15) row[i] = color;
      else if (a) row[i] = blend(row[i], color, a * 17U);
    }
  }
}

/* y is the baseline. Returns the width in pixels; draws nothing for 0 ink. */
static int32_t letters(const baked_font_t *font, int32_t x, int32_t y, const char *text,
                       uint32_t color, bool draw) {
  int32_t at = 0; /* 1/64 px */
  unsigned last = font->count;
  while (*text) {
    unsigned code = (uint8_t)*text++;
    if (code >= 0xc0) { /* UTF-8 of two or three bytes */
      int more = code >= 0xe0 ? 2 : 1;
      code &= more == 2 ? 15U : 31U;
      while (more-- && *text) code = code << 6 | ((uint8_t)*text++ & 63U);
    }
    unsigned n = find(font->codes, font->count, code);
    if (n == font->count) continue;
    if (last != font->count) {
      unsigned pair = find(font->pair, font->pairs, last << 8 | n);
      if (pair != font->pairs) at += font->kern[pair];
    }
    int32_t place = (at * font->phases + 32) >> 6;
    if (draw)
      cell(font, font->cells + n * font->phases + place % font->phases,
           x + place / font->phases, y, color);
    at += font->advance[n];
    last = n;
  }
  return (at + 32) >> 6;
}

static void label(const baked_font_t *font, int32_t x, int32_t y, int32_t h, const char *text,
                  uint32_t color) {
  letters(font, x, y + (h + font->cap) / 2, text, color, true);
}

static void label_right(const baked_font_t *font, int32_t right, int32_t y, int32_t h,
                        const char *text, uint32_t color) {
  label(font, right - letters(font, 0, 0, text, 0, false), y, h, text, color);
}

/* ---- the scene ---- */

static const char *const names[TESTS] = {
  "Tło całego okna", "Cień okna", "Białe okno bez cienia", "1000 liter",
  "Cała scena", "Krok przesuwania, samo liczenie",
  "Przesuwanie na ekranie", "Przesuwanie bez cieni",
};

static size_t number(char *out, uint32_t value) {
  char digits[10];
  size_t n = 0, length = 0;
  do digits[n++] = (char)('0' + value % 10); while (value /= 10);
  while (n) out[length++] = digits[--n];
  out[length] = 0;
  return length;
}

static void result(char *out, int i) {
  bool rate = i >= TESTS - 2;
  uint32_t tenths = rate ? results[i] : (results[i] + 5) / 10;
  size_t n = number(out, tenths / 10);
  out[n++] = ',';
  out[n++] = (char)('0' + tenths % 10);
  strcpy(out + n, rate ? " na sekundę" : " ms");
}

static void frame(const win_t *win, const char *title) {
  if (shadows) shadow(win);
  rounded(win->x, win->y, win->w, win->h, EDGE);
  rounded(win->x + 1, win->y + 1, win->w - 2, win->h - 2, PAPER);
  label(&font_strong, win->x + 20, win->y, BAR, title, DIM);
}

static void draw_back(void) {
  const win_t *w = &back;
  char text[40];
  frame(w, "Próba szybkości");
  label(&font_title, w->x + 20, w->y + BAR, 24,
        measured < TESTS ? "Mierzę, chwilę to potrwa…" : "Gotowe. Zrób zdjęcie tego okna", INK);
  for (int i = 0; i < TESTS; ++i) {
    int32_t y = w->y + BAR + 36 + i * ROW;
    if (i % 2 == 0) fill(w->x + 12, y, w->w - 24, ROW, SIDE);
    label(&font_text, w->x + 20, y, ROW, names[i], INK);
    if (i < measured) {
      result(text, i);
      label_right(&font_strong, w->x + w->w - 20, y, ROW, text, TINT);
    }
  }
  int32_t y = w->y + BAR + 36 + TESTS * ROW + 12;
  label(&font_text, w->x + 20, y, 20, "Pod 16 ms znaczy płynnie. Wyniki są też w pliku", DIM);
  label(&font_text, w->x + 20, y + 20, 20, "„Próba szybkości.txt” w Domu.", DIM);
}

static void draw_front(void) {
  static const char *const lines[] = {
    "Złap mnie za górę i poprzesuwaj.", "Sunę gładko czy skaczę?", "",
    "S: cienie włączone albo nie", "R: zmierz jeszcze raz", "Esc: koniec",
  };
  frame(&front, "Notatki.txt");
  for (unsigned i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i)
    label(&font_text, front.x + 20, front.y + BAR + (int32_t)i * 22, 22, lines[i], INK);
}

static void draw(box_t part) {
  clip = (box_t){max(0, part.x0), max(0, part.y0), min(WIDTH, part.x1), min(HEIGHT, part.y1)};
  if (clip.x0 >= clip.x1 || clip.y0 >= clip.y1) return;
  ground();
  draw_back();
  draw_front();
}

static const box_t everything = {0, 0, WIDTH, HEIGHT};

static void show(box_t part) {
  gemos_canvas_rect_t r = {part.x0, part.y0, part.x1 - part.x0, part.y1 - part.y0};
  if (gemos_canvas_present(window, &screen, r) != GEMOS_OK) gemos_exit(2);
}

static box_t reach(const win_t *w) {
  return (box_t){w->x - SHADOW, w->y + DROP - SHADOW, w->x + w->w + SHADOW,
                 w->y + w->h + DROP + SHADOW};
}

/* Moves the small window; returns what has to be drawn again. */
static box_t move_to(int32_t x, int32_t y) {
  box_t a = reach(&front);
  front.x = max(40 - front.w, min(WIDTH - 40, x));
  front.y = max(0, min(HEIGHT - BAR, y));
  box_t b = reach(&front);
  return (box_t){min(a.x0, b.x0), min(a.y0, b.y0), max(a.x1, b.x1), max(a.y1, b.y1)};
}

/* ---- measuring ---- */

static void step(int test) {
  static int turn;
  clip = everything;
  switch (test) {
  case 0: ground(); break;
  case 1: shadow(&back); break;
  case 2: rounded(back.x, back.y, back.w, back.h, PAPER); break;
  case 3:
    for (int i = 0; i < 25; ++i) /* 25 times 40 letters */
      letters(&font_text, 40, 40 + i * 15, "Zażółć gęślą jaźń, a potem pójdź na spac",
              INK, true);
    break;
  case 4: draw(everything); break;
  default: ++turn; draw(move_to(front.x + (turn & 1 ? 8 : -8), front.y)); break;
  }
}

/* Puts aside events; true when the window is to close. */
static bool closing(uint32_t wait) {
  gemos_console_event_t event;
  while (gemos_canvas_wait(window, &event, wait) == 1) {
    if (event.type == GEMOS_CONSOLE_EVENT_CLOSE_REQUEST) return true;
    wait = 0;
  }
  return false;
}

static void save(void) {
  static const char path[] = "/Home/Próba szybkości.txt";
  char text[512], value[40];
  size_t n = 0;
  strcpy(text, "GemOS 2.0, próba szybkości\n");
  n = strlen(text);
  for (int i = 0; i < TESTS; ++i) {
    size_t line = n;
    result(value, i);
    strcpy(text + n, names[i]); n += strlen(names[i]);
    strcpy(text + n, ": "); n += 2;
    strcpy(text + n, value); n += strlen(value);
    text[n++] = '\n';
    (void)gemos_debug_write(text + line, n - line);
  }
  (void)gemos_file_write(path, text, n);
}

static bool measure(void) {
  measured = 0;
  shadows = true;
  (void)move_to(HOME_X - 100, HOME_Y); /* over the large one, as windows lie */
  for (int i = 0; i < TESTS - 2; ++i) {
    draw(everything);
    show(everything);
    if (closing(150)) return false; /* the desktop draws it first */
    uint32_t start = (uint32_t)gemos_ticks_ms(), spent, runs = 0;
    do { step(i); ++runs; spent = (uint32_t)gemos_ticks_ms() - start; } while (spent < MIN_MS);
    results[i] = spent * 100U / runs;
    ++measured;
  }
  for (int i = TESTS - 2; i < TESTS; ++i) {
    shadows = i == TESTS - 2;
    draw(everything);
    show(everything);
    if (closing(150)) return false;
    uint32_t start = (uint32_t)gemos_ticks_ms(), spent = 0, runs = 0;
    int32_t dx = -6, dy = -3;
    while (spent < DRAG_MS) {
      if (front.x + dx < 40 || front.x + dx > WIDTH - front.w - 10) dx = -dx;
      if (front.y + dy < 20 || front.y + dy > HEIGHT - front.h - 10) dy = -dy;
      box_t part = move_to(front.x + dx, front.y + dy);
      draw(part);
      show((box_t){max(0, part.x0), max(0, part.y0), min(WIDTH, part.x1), min(HEIGHT, part.y1)});
      if (closing(1)) return false; /* and the desktop puts it on the screen */
      ++runs;
      spent = (uint32_t)gemos_ticks_ms() - start;
    }
    results[i] = runs * 10000U / spent;
    ++measured;
  }
  shadows = true;
  (void)move_to(HOME_X, HOME_Y);
  draw(everything);
  show(everything);
  save();
  return true;
}

int main(void) {
  screen = (gemos_surface_t){malloc((size_t)WIDTH * HEIGHT * 4U), WIDTH, HEIGHT, WIDTH};
  if (!screen.pixels || !make_shadow(&back) || !make_shadow(&front)) return 1;
  for (int32_t y = 0; y < ROUND; ++y)
    for (int32_t x = 0; x < ROUND; ++x)
      corner[y][x] = (uint8_t)max(0, min(255, 128 - distance(x, y, 99, 99, ROUND) * 16));
  window = gemos_canvas_open("GemOS 2.0", WIDTH, HEIGHT,
      GEMOS_ICON_SYSTEM | GEMOS_CANVAS_FIXED_WINDOW | GEMOS_WINDOW_UNICODE);
  if (window < 0) return 1;
  if (!measure()) return 0;

  bool held = false;
  int32_t grab_x = 0, grab_y = 0;
  for (;;) {
    gemos_console_event_t event;
    bool moved = false;
    int32_t x = 0, y = 0;
    uint32_t wait = GEMOS_WAIT_FOREVER;
    /* everything that waits at once: only the last place of the mouse counts */
    while (gemos_canvas_wait(window, &event, wait) == 1) {
      wait = 0;
      if (event.type == GEMOS_CONSOLE_EVENT_CLOSE_REQUEST) return 0;
      if (event.type == GEMOS_CONSOLE_EVENT_KEY) {
        uint32_t key = event.character;
        if (key == GEMOS_KEY_ESC) return 0;
        if (key == 's' || key == 'S') { shadows = !shadows; draw(everything); show(everything); }
        if ((key == 'r' || key == 'R') && !measure()) return 0;
      } else {
        int32_t ex = (int32_t)event.key_code, ey = (int32_t)event.character;
        if (event.type == GEMOS_WINDOW_LEFT_PRESS) {
          held = ex >= front.x && ex < front.x + front.w && ey >= front.y && ey < front.y + BAR;
          grab_x = ex - front.x;
          grab_y = ey - front.y;
        } else if (event.type == GEMOS_WINDOW_LEFT_RELEASE) held = false;
        else if (event.type == GEMOS_WINDOW_POINTER_MOVE && held) { moved = true; x = ex; y = ey; }
      }
    }
    if (moved) {
      box_t part = move_to(x - grab_x, y - grab_y);
      draw(part);
      show((box_t){max(0, part.x0), max(0, part.y0), min(WIDTH, part.x1), min(HEIGHT, part.y1)});
    }
  }
}
