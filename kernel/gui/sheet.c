#include "sheet.h"
#include "../../apps/system/zones.h"
#include "../../drivers/serial.h"
#include "../fs/gemfs.h"
#include "../include/gui_loop.h"
#include "../include/heap.h"
#include "../ui/palette.h"
#include "../ui/ui_scale.h"
#include "wm/wm.h"
#include <gemos/console_abi.h>
#include <gemos/paths.h>
#include <gemos/syscall_abi.h>
#include <gemos/utf8.h>
#include <string.h>

#define ROWS 7
#define ROW 27
#define WIDTH 424
#define FILES_MAX 256
#define NAME_MAX 56

enum { BUTTON = 1, UP = 10, NAME = 11, ENDING = 20, GO = 30, CANCEL = 31, REPLACE = 32,
       KEEP = 33, SCROLL_UP = 34, SCROLL_DOWN = 35, FILE_ROW = 100 };

typedef struct {
  char name[NAME_MAX];
  bool folder, fits;
} file_t;

typedef struct {
  window_t *owner;
  gemos_sheet_t ask;
  sheet_answer_t answer;
  zones_t zones;
  file_t *files;
  int count, first, chosen;
  char folder[128], name[NAME_MAX];
  bool fresh;   /* the whole name is selected: typing replaces it */
  bool replace; /* asks whether to write over a file */
  int ending;
  uint32_t pressed_at;
  int pressed;
} sheet_t;

static sheet_t sheets[4];

static sheet_t *of(const window_t *owner) {
  for (unsigned i = 0; owner && i < sizeof(sheets) / sizeof(sheets[0]); ++i)
    if (sheets[i].owner == owner) return &sheets[i];
  return NULL;
}

static int height_of(const sheet_t *s) {
  if (s->ask.kind == GEMOS_SHEET_ASK || s->replace) return 146;
  return (s->ask.kind == GEMOS_SHEET_SAVE ? 190 : 148) + ROWS * ROW;
}

rect_t sheet_area(const window_t *owner) {
  const sheet_t *s = of(owner);
  if (!s) return (rect_t){0, 0, 0, 0};
  rect_t f = owner->frame_rect, area = wm_work_area();
  int w = s->ask.kind == GEMOS_SHEET_ASK || s->replace ? 380 : WIDTH, h = height_of(s);
  int x = f.x + (f.w - w) / 2, y = f.y + (f.h - h) / 2;
  if (x > area.w - 12 - w) x = area.w - 12 - w;
  if (y > area.h - 8 - h) y = area.h - 8 - h;
  return (rect_t){x < 12 ? 12 : x, y < 8 ? 8 : y, w, h};
}

static void damage(const window_t *owner) {
  rect_t r = ui_shadow_bounds(sheet_area(owner), &ui_shadow_sheet), f = owner->frame_rect;
  kernel_damage(r.x, r.y, r.w, r.h);
  kernel_damage(f.x, f.y, f.w, f.h);
}

/* ---- files ---- */

/* The n-th ending of ".png.bmp", without its dot's neighbours */
static bool ending_at(const char *list, int n, char out[12]) {
  while (*list) {
    size_t length = 1;
    while (list[length] && list[length] != '.') ++length;
    if (!n--) {
      if (length > 11) length = 11;
      memcpy(out, list, length);
      out[length] = '\0';
      return true;
    }
    list += length;
  }
  return false;
}

static char small(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static bool ends_with(const char *name, const char *ending) {
  size_t n = strlen(name), m = strlen(ending);
  if (m >= n) return false;
  for (name += n - m; *ending; ++name, ++ending)
    if (small(*name) != small(*ending)) return false;
  return true;
}

static bool offered(const sheet_t *s, const char *name) {
  char ending[12];
  if (!s->ask.endings[0]) return true;
  for (int i = 0; ending_at(s->ask.endings, i, ending); ++i)
    if (ends_with(name, ending)) return true;
  return false;
}

static bool before(const file_t *a, const file_t *b) {
  if (a->folder != b->folder) return a->folder;
  const char *p = a->name, *q = b->name;
  while (*p && small(*p) == small(*q)) { ++p; ++q; }
  return small(*p) < small(*q);
}

static void take(void *ctx, const gemfs_entry_t *entry) {
  sheet_t *s = ctx;
  file_t file = {.folder = entry->type == GEMFS_TYPE_DIR};
  if (s->count == FILES_MAX || ends_with(entry->name, ".elf")) return;
  strncpy(file.name, entry->name, sizeof(file.name) - 1);
  file.fits = file.folder || offered(s, file.name);
  int at = s->count++;
  for (; at && before(&file, &s->files[at - 1]); --at) s->files[at] = s->files[at - 1];
  s->files[at] = file;
}

static void go(sheet_t *s, const char *folder) {
  if (folder != s->folder) strncpy(s->folder, folder, sizeof(s->folder) - 1);
  s->count = s->first = 0;
  s->chosen = -1;
  if (gemfs_list(s->folder, take, s, NULL) < 0 && strcmp(s->folder, "/")) {
    strcpy(s->folder, "/");
    s->count = 0;
    (void)gemfs_list(s->folder, take, s, NULL);
  }
}

static bool join(const sheet_t *s, const char *name, char out[128]) {
  size_t n = strlen(s->folder), m = strlen(name);
  if (n + m + 2 > 128) return false;
  memcpy(out, s->folder, n);
  if (n > 1) out[n++] = '/';
  memcpy(out + n, name, m + 1);
  return true;
}

static void enter(sheet_t *s, const char *name) {
  char path[128];
  if (join(s, name, path)) go(s, path);
}

static void up(sheet_t *s) {
  char *slash = strrchr(s->folder, '/');
  if (!slash || !s->folder[1]) return;
  if (slash == s->folder) ++slash;
  *slash = '\0';
  go(s, s->folder);
}

static void stem(char *name, const sheet_t *s) {
  char ending[12];
  for (int i = 0; ending_at(s->ask.endings, i, ending); ++i) {
    if (!ends_with(name, ending)) continue;
    name[strlen(name) - strlen(ending)] = '\0';
    return;
  }
}

static void begin(sheet_t *s) {
  const char *slash = strrchr(s->ask.path, '/');
  gemfs_stat_t stat;
  strcpy(s->folder, GEMOS_HOME_PATH);
  s->name[0] = '\0';
  s->ending = 0;
  if (s->ask.path[0] == '/' && gemfs_stat(s->ask.path, &stat) == GEMFS_OK && stat.type == GEMFS_TYPE_DIR) {
    strcpy(s->folder, s->ask.path);
  } else if (slash) {
    size_t n = (size_t)(slash - s->ask.path);
    memcpy(s->folder, s->ask.path, n ? n : 1);
    s->folder[n ? n : 1] = '\0';
    strncpy(s->name, slash + 1, sizeof(s->name) - 1);
  } else {
    strncpy(s->name, s->ask.path, sizeof(s->name) - 1);
  }
  if (s->ask.kind == GEMOS_SHEET_SAVE) {
    char ending[12];
    for (int i = 0; ending_at(s->ask.endings, i, ending); ++i)
      if (ends_with(s->name, ending)) s->ending = i;
    stem(s->name, s);
    s->fresh = true;
  } else {
    s->name[0] = '\0';
  }
  go(s, s->folder);
}

/* ---- opening and answering ---- */

int sheet_open(window_t *owner, const gemos_sheet_t *ask, sheet_answer_t answer) {
  sheet_close(owner);
  sheet_t *s = NULL;
  for (unsigned i = 0; i < sizeof(sheets) / sizeof(sheets[0]) && !s; ++i)
    if (!sheets[i].owner) s = &sheets[i];
  if (!s) return GEMOS_ERR_BUSY;
  memset(s, 0, sizeof(*s));
  s->ask = *ask;
  s->answer = answer;
  s->chosen = s->pressed = -1;
  if (ask->kind != GEMOS_SHEET_ASK) {
    s->files = kalloc(FILES_MAX * sizeof(*s->files));
    if (!s->files) return GEMOS_ERR_NOMEM;
    begin(s);
  }
  s->owner = owner;
  damage(owner);
  serial_print("[SHEET] ");
  serial_print(ask->kind == GEMOS_SHEET_OPEN ? "Open" : ask->kind == GEMOS_SHEET_SAVE ? "Save as" : "Question");
  rect_t r = sheet_area(owner);
  serial_print(" x="); serial_print_dec((uint32_t)r.x);
  serial_print(" y="); serial_print_dec((uint32_t)r.y);
  serial_print(" w="); serial_print_dec((uint32_t)r.w);
  serial_print(" h="); serial_print_dec((uint32_t)r.h);
  serial_print("\n");
  return GEMOS_OK;
}

void sheet_close(window_t *owner) {
  sheet_t *s = of(owner);
  if (!s) return;
  damage(owner);
  if (s->files) kfree(s->files);
  s->files = NULL;
  s->owner = NULL;
}

static void finish(sheet_t *s, uint32_t answer, const char *path) {
  window_t *owner = s->owner;
  sheet_answer_t tell = s->answer;
  char kept[128] = "";
  if (path) strcpy(kept, path);
  sheet_close(owner);
  serial_print("[SHEET] Answer ");
  serial_print_dec(answer);
  serial_print("\n");
  tell(owner, answer, kept);
}

static int last_button(const sheet_t *s) {
  int n = 0;
  while (n < (int)GEMOS_SHEET_BUTTONS && s->ask.button[n][0]) ++n;
  return n;
}

static bool file_name(const sheet_t *s, char out[NAME_MAX]) {
  char ending[12] = "";
  size_t n = strlen(s->name);
  while (n && s->name[n - 1] == ' ') --n;
  (void)ending_at(s->ask.endings, s->ending, ending);
  char known[12];
  for (int i = 0; ending_at(s->ask.endings, i, known); ++i)
    if (ends_with(s->name, known)) ending[0] = '\0'; /* typed with its ending */
  if (!n || n + strlen(ending) >= NAME_MAX) return false;
  memcpy(out, s->name, n);
  strcpy(out + n, ending);
  return true;
}

static void settle(sheet_t *s, bool sure) {
  char path[128], name[NAME_MAX];
  gemfs_stat_t stat;
  if (s->ask.kind == GEMOS_SHEET_OPEN) {
    if (s->chosen < 0) return;
    const file_t *f = &s->files[s->chosen];
    if (f->folder) enter(s, f->name);
    else if (f->fits && join(s, f->name, path)) finish(s, 1, path);
    return;
  }
  if (!file_name(s, name) || !join(s, name, path)) return;
  if (!sure && gemfs_stat(path, &stat) == GEMFS_OK) {
    damage(s->owner);
    s->replace = true;
    return;
  }
  finish(s, 1, path);
}

/* ---- drawing ---- */

static const char *folder_name(const sheet_t *s) {
  if (!strcmp(s->folder, GEMOS_HOME_PATH)) return T("Home");
  if (!s->folder[1]) return T("System");
  return strrchr(s->folder, '/') + 1;
}

static unsigned sign_of(const file_t *f) {
  if (f->folder) return GEMOS_SIGN_FOLDER;
  if (ends_with(f->name, ".rtf")) return GEMOS_SIGN_RICH;
  if (ends_with(f->name, ".png") || ends_with(f->name, ".jpg") || ends_with(f->name, ".jpeg") ||
      ends_with(f->name, ".bmp")) return GEMOS_SIGN_IMAGE;
  return GEMOS_SIGN_TEXT;
}

static int button(sheet_t *s, gfx_context_t *ctx, int right, int y, const char *text, unsigned look, int id) {
  int w = ui_button_width(text);
  rect_t r = {right - w, y, w, UI_CONTROL_HEIGHT};
  ui_button(ctx, r, text, look, look & GEMOS_LOOK_OFF ? 0 : zones_add(&s->zones, id, r));
  return r.x - 8;
}

static void draw_question(sheet_t *s, gfx_context_t *ctx, rect_t r) {
  char title[160];
  bool red = !s->replace && s->ask.danger;
  char name[NAME_MAX];
  if (s->replace && file_name(s, name)) {
    system_append(system_append(title, T("Replace %?") "\2"), name);
  }
  sign_draw(ctx, r.x + 22, r.y + 22, 32, s->replace ? GEMOS_SIGN_WARN : s->ask.sign, red ? UI_ERROR : UI_ACCENT);
  font_label(ctx, (rect_t){r.x + 70, r.y + 17, 290, 24}, s->replace ? title : s->ask.title, UI_TITLE, UI_INK, 0);
  system_paragraph(ctx, r.x + 70, r.y + 46, 290, 19,
                   s->replace ? T("A file with this name is already here.") : s->ask.text, UI_TEXT, UI_MUTED);
  int x = r.x + 362, y = r.y + 102;
  if (s->replace) {
    x = button(s, ctx, x, y, T("Replace"), GEMOS_LOOK_MAIN, REPLACE);
    button(s, ctx, x, y, T("Cancel"), 0, KEEP);
    return;
  }
  for (int i = 0; i < last_button(s); ++i)
    x = button(s, ctx, x, y, s->ask.button[i], i ? 0 : red ? GEMOS_LOOK_RED : GEMOS_LOOK_MAIN, BUTTON + i);
}

static void draw_files(sheet_t *s, gfx_context_t *ctx, rect_t r) {
  bool save = s->ask.kind == GEMOS_SHEET_SAVE;
  int x = r.x + 22, y = r.y + 16;
  char ending[12] = "";
  font_label(ctx, (rect_t){x, y, 300, 24}, save ? T("Save as") : T("Open"), UI_TITLE, UI_INK, 0);
  y += 34;
  if (save) {
    rect_t field = {x, y, r.w - 44, 30};
    int state = zones_add(&s->zones, NAME, field);
    ui_field(ctx, field, s->name, GEMOS_LOOK_FOCUS | (s->fresh ? GEMOS_LOOK_CHOSEN : 0), state);
    (void)ending_at(s->ask.endings, s->ending, ending);
    int end = x + 10 + font_text_width(s->name, UI_TEXT) + 3;
    if (end < field.x + field.w - 50)
      font_label(ctx, (rect_t){end, y, 48, 30}, ending, UI_TEXT, UI_MUTED, 0);
    y += 42;
  }
  int title = x;
  if (s->folder[1]) {
    rect_t back = {x - 7, y - 1, 26, 26};
    ui_tool(ctx, back, GEMOS_SIGN_BACK, 0, zones_add(&s->zones, UP, back));
    title += 23;
  }
  font_label(ctx, (rect_t){title, y, 300, 24}, folder_name(s), UI_STRONG, UI_INK, 0);
  y += 28;
  rect_t box = {r.x + 16, y, r.w - 32, ROWS * ROW + 8};
  ui_round_fill(ctx, box, 9, UI_SIDE);
  if (!s->count) font_label(ctx, box, T("Nothing here yet"), UI_TEXT, UI_MUTED, 1);
  for (int i = s->first; i < s->count && i < s->first + ROWS; ++i) {
    const file_t *f = &s->files[i];
    rect_t row = {box.x + 4, box.y + 4 + (i - s->first) * ROW, box.w - (s->count > ROWS ? 18 : 8), ROW};
    bool lit = i == s->chosen;
    ui_row(ctx, row, lit ? GEMOS_LOOK_CHOSEN : 0, f->fits ? zones_add(&s->zones, FILE_ROW + i, row) : 0);
    sign_draw_color(ctx, row.x + 8, row.y + 4, 19, sign_of(f));
    if (!f->fits) ui_round_veil(ctx, (rect_t){row.x + 8, row.y + 4, 19, 19}, 0, UI_SIDE, 150);
    font_label(ctx, (rect_t){row.x + 36, row.y, row.w - 44, ROW}, f->name, lit ? UI_STRONG : UI_TEXT,
               f->fits ? UI_INK : UI_TRACK, 0);
  }
  if (s->count > ROWS) {
    rect_t track = {box.x + box.w - 11, box.y + 6, 6, box.h - 12};
    int h = track.h * ROWS / s->count;
    if (h < 20) h = 20;
    int top = track.y + (track.h - h) * s->first / (s->count - ROWS);
    (void)zones_add(&s->zones, SCROLL_UP, (rect_t){track.x - 4, box.y, 14, top - box.y});
    (void)zones_add(&s->zones, SCROLL_DOWN, (rect_t){track.x - 4, top + h, 14, box.y + box.h - top - h});
    ui_round_fill(ctx, (rect_t){track.x, top, 6, h}, 3, UI_TRACK);
  }
  y = r.y + r.h - 44;
  char other[12];
  if (save && ending_at(s->ask.endings, 1, other)) {
    rect_t parts = {x, y, 116, UI_CONTROL_HEIGHT};
    ui_round_fill(ctx, parts, UI_CONTROL_RADIUS, UI_BUTTON);
    for (int i = 0; i < 2 && ending_at(s->ask.endings, i, other); ++i) {
      rect_t part = {x + i * 58, y, 58, UI_CONTROL_HEIGHT};
      for (char *c = other + 1; *c; ++c) if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
      ui_segment(ctx, part, other + 1, s->ending == i ? GEMOS_LOOK_CHOSEN : 0, zones_add(&s->zones, ENDING + i, part));
    }
  }
  bool off = save ? !s->name[0] : s->chosen < 0;
  int right = button(s, ctx, r.x + r.w - 22, y, save ? T("Save") : T("Open"),
                     GEMOS_LOOK_MAIN | (off ? GEMOS_LOOK_OFF : 0), GO);
  button(s, ctx, right, y, T("Cancel"), 0, CANCEL);
}

void sheet_render(window_t *owner) {
  sheet_t *s = of(owner);
  if (!s) return;
  gfx_context_t *ctx = &owner->ctx;
  rect_t r = sheet_area(owner);
  ui_round_veil(ctx, owner->frame_rect, owner->maximized ? 0 : UI_WINDOW_RADIUS, UI_SHADE, ui_dark() ? 128 : 51);
  ui_shadow(ctx, r, UI_SHEET_RADIUS, &ui_shadow_sheet);
  ui_round_fill(ctx, r, UI_SHEET_RADIUS, UI_PAPER);
  zones_begin(&s->zones, owner);
  if (s->ask.kind == GEMOS_SHEET_ASK || s->replace) draw_question(s, ctx, r);
  else draw_files(s, ctx, r);
  ui_round_ring(ctx, r, UI_SHEET_RADIUS, 1, UI_LINE);
}

/* ---- pointer and keys ---- */

static void choose(sheet_t *s, int i) {
  if (i < 0 || i >= s->count) return;
  s->chosen = i;
  if (i < s->first) s->first = i;
  if (i >= s->first + ROWS) s->first = i - ROWS + 1;
  if (s->ask.kind == GEMOS_SHEET_SAVE && !s->files[i].folder && s->files[i].fits) {
    strcpy(s->name, s->files[i].name);
    stem(s->name, s);
    s->fresh = false;
  }
}

static void step(sheet_t *s, int by) {
  int i = s->chosen < 0 ? by > 0 ? 0 : s->count - 1 : s->chosen + by;
  while (i >= 0 && i < s->count && !s->files[i].fits) i += by > 0 ? 1 : -1;
  choose(s, i);
}

static void scroll(sheet_t *s, int by) {
  int last = s->count > ROWS ? s->count - ROWS : 0;
  s->first += by;
  s->first = s->first < 0 ? 0 : s->first > last ? last : s->first;
}

static void handle_key(sheet_t *s, const event_t *event) {
  uint32_t key = event->data.key.character;
  if (s->replace) {
    if (key == GEMOS_KEY_ENTER) settle(s, true);
    else if (key == GEMOS_KEY_ESC) { damage(s->owner); s->replace = false; }
    return;
  }
  if (s->ask.kind == GEMOS_SHEET_ASK) {
    /* Y and N are the keys of the questions in GemOS 1 */
    int last = last_button(s);
    if (key == GEMOS_KEY_ENTER || ((key | 32U) == 'y')) finish(s, 1, NULL);
    else if (key == GEMOS_KEY_ESC) finish(s, last > 1 ? (uint32_t)last : 0, NULL);
    else if ((key | 32U) == 'n' && last == 3) finish(s, 2, NULL);
    return;
  }
  if (key == GEMOS_KEY_ESC) { finish(s, 0, NULL); return; }
  if (key == GEMOS_KEY_ENTER) {
    if (s->chosen >= 0 && s->files[s->chosen].folder) enter(s, s->files[s->chosen].name);
    else settle(s, false);
    return;
  }
  if (key == GEMOS_KEY_UP || key == GEMOS_KEY_DOWN) { step(s, key == GEMOS_KEY_UP ? -1 : 1); return; }
  if (key == GEMOS_KEY_PAGE_UP || key == GEMOS_KEY_PAGE_DOWN) { scroll(s, key == GEMOS_KEY_PAGE_UP ? -ROWS : ROWS); return; }
  if (s->ask.kind == GEMOS_SHEET_OPEN) {
    if (key == GEMOS_KEY_BACKSPACE) up(s);
    for (int i = 1; key > 32 && key < 127 && i <= s->count; ++i) { /* the next name with this letter */
      int at = (s->chosen + i + s->count) % s->count;
      if (small(s->files[at].name[0]) == small((char)key) && s->files[at].fits) { choose(s, at); break; }
    }
    return;
  }
  size_t n = strlen(s->name);
  if (key == GEMOS_KEY_BACKSPACE) n = s->fresh ? 0 : gemos_utf8_prev(s->name, n);
  else if (gemos_utf8_printable(key) && key != '/' &&
           !(event->data.key.modifiers & (GEMOS_KEYMOD_CTRL | GEMOS_KEYMOD_ALT))) {
    char bytes[4];
    unsigned length = (unsigned)gemos_utf8_encode(key, bytes);
    if (s->fresh) n = 0;
    if (n + length + 8 >= sizeof(s->name)) return;
    memcpy(s->name + n, bytes, length);
    n += length;
  } else return;
  s->name[n] = '\0';
  s->fresh = false;
  s->chosen = -1;
}

void sheet_event(window_t *owner, const event_t *event) {
  sheet_t *s = of(owner);
  if (!s) return;
  if (event->type == EVENT_KEY_PRESS) {
    handle_key(s, event);
    if (of(owner)) damage(owner);
    return;
  }
  int hit = zones_event(&s->zones, event);
  if (event->type != EVENT_MOUSE_RELEASE || !hit) return;
  if (hit >= FILE_ROW) {
    int i = hit - FILE_ROW;
    bool twice = s->pressed == i && event->data.mouse.time_ms - s->pressed_at < 500U;
    s->pressed = i;
    s->pressed_at = event->data.mouse.time_ms;
    if (s->files[i].folder && twice) { s->pressed = -1; enter(s, s->files[i].name); }
    else {
      choose(s, i);
      if (twice) { settle(s, false); if (!of(owner)) return; }
    }
  } else if (hit >= BUTTON && hit < BUTTON + (int)GEMOS_SHEET_BUTTONS) { finish(s, (uint32_t)hit, NULL); return; }
  else if (hit == UP) up(s);
  else if (hit == NAME) s->fresh = false;
  else if (hit == ENDING || hit == ENDING + 1) s->ending = hit - ENDING;
  else if (hit == CANCEL) { finish(s, 0, NULL); return; }
  else if (hit == SCROLL_UP || hit == SCROLL_DOWN) scroll(s, hit == SCROLL_UP ? -ROWS : ROWS);
  else if (hit == KEEP) { damage(owner); s->replace = false; }
  else { settle(s, hit == REPLACE); if (!of(owner)) return; }
  damage(owner);
}
