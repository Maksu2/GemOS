/* Editor: plain text in comfortable letters. The first line is a title, as
 * in a notebook; a wide window keeps the text in a column. */
#include "../common/malloc.h"
#include "../common/ui.h"
#include "textedit_document.h"
#include <gemos/paths.h>
#include <gemos/utf8.h>

enum { WIDTH = 440, HEIGHT = 366, COLUMN = 520, PACE = 22, HEAD_PACE = 34, TOP = 44 };
typedef enum { NEXT_NONE, NEXT_CLOSE, NEXT_NEW, NEXT_OPEN } next_t;
typedef enum { SHEET_NONE, SHEET_UNSAVED, SHEET_OPEN, SHEET_SAVE } sheet_t;

typedef struct { uint32_t from, to; } row_t; /* to: without the line's end */

static utextedit_document_t doc;
static char file[UTEXTEDIT_DOC_MAX + 2U]; /* files and the clipboard pass here */
static ui_frame_t frame;
static int32_t window, width = WIDTH, height = HEIGHT;
static row_t *rows;
static uint32_t row_count, row_room, heads, top;
static char path[128], find[64];
static size_t find_length;
static bool finding, find_fresh, dirty = true, laid, done, dragging;
static const char *note = "";
static bool note_error;
static next_t next;
static sheet_t sheet;
static int32_t wanted_x = -1; /* where up and down aim */
static uint32_t pressed_at, pressed_offset;
static int32_t pressed_x, pressed_y;

static int32_t min(int32_t a, int32_t b) { return a < b ? a : b; }

static void say(const char *text, bool error) { note = text; note_error = error; dirty = true; }

/* ---- rows ---- */

static int32_t column_w(void) { return min(width - 44, COLUMN); }
static int32_t column_x(void) { return (width - column_w()) / 2; }
static uint32_t size_of(uint32_t row) { return row < heads ? UI_HEAD : UI_BODY; }
static int32_t pace_of(uint32_t row) { return row < heads ? HEAD_PACE : PACE; }

static uint32_t fit(uint32_t from, uint32_t to, uint32_t size, int32_t room, int32_t *used) {
  uint32_t all = 0;
  *used = 0;
  while (from < to) { /* the system measures 512 bytes at a time */
    uint32_t n = to - from, one = 0;
    if (n > 512) {
      n = 512;
      while (n && ((uint8_t)doc.text[from + n] & 0xc0U) == 0x80U) --n;
    }
    int32_t got = gemos_syscall4(SYS_text_fit, (uintptr_t)(doc.text + from), n | size << 16,
                                 (uint32_t)(room - *used), (uintptr_t)&one);
    if (got <= 0) break;
    all += (uint32_t)got;
    *used += (int32_t)one;
    from += (uint32_t)got;
    if ((uint32_t)got < n) break;
  }
  return all;
}

static int32_t x_of(uint32_t row, uint32_t offset) {
  int32_t used;
  if (offset > rows[row].to) offset = rows[row].to;
  (void)fit(rows[row].from, offset, size_of(row), 8192, &used);
  return used;
}

static void add_row(uint32_t from, uint32_t to) {
  if (row_count == row_room) {
    uint32_t room = row_room ? row_room * 2 : 256;
    row_t *more = realloc(rows, room * sizeof(*rows));
    if (!more) return;
    rows = more;
    row_room = room;
  }
  rows[row_count++] = (row_t){from, to};
}

static void lay_out(void) {
  int32_t room = column_w(), used;
  row_count = heads = 0;
  for (uint32_t from = 0;;) {
    uint32_t end = from;
    while (end < doc.length && doc.text[end] != '\n') ++end;
    bool head = from == 0;
    do {
      uint32_t n = fit(from, end, head ? UI_HEAD : UI_BODY, room, &used), to = from + n;
      if (to < end) { /* back to a space, which stays at the end of the row */
        uint32_t space = to;
        while (space > from && doc.text[space - 1] != ' ') --space;
        if (doc.text[to] == ' ') space = to + 1;
        if (space > from) to = space;
        else if (!n) { /* narrower than one letter */
          to = from + 1;
          while (to < end && ((uint8_t)doc.text[to] & 0xc0U) == 0x80U) ++to;
        }
      }
      add_row(from, to);
      from = to;
    } while (from < end);
    if (head) heads = row_count;
    if (end == doc.length) break;
    from = end + 1;
  }
  laid = true;
}

static uint32_t row_of(uint32_t offset) {
  uint32_t low = 0, high = row_count;
  while (low + 1 < high) {
    uint32_t middle = (low + high) / 2;
    if (rows[middle].from <= offset) low = middle;
    else high = middle;
  }
  return low;
}

static uint32_t offset_at(uint32_t row, int32_t x) {
  int32_t used;
  row_t r = rows[row];
  uint32_t n = fit(r.from, r.to, size_of(row), x < 0 ? 0 : x, &used), at = r.from + n;
  if (at < r.to) { /* the nearer side of the letter */
    uint32_t after = at + 1;
    while (after < r.to && ((uint8_t)doc.text[after] & 0xc0U) == 0x80U) ++after;
    if (x_of(row, after) - x < x - used) at = after;
  }
  /* the space a row ends with belongs before the next row */
  if (at == r.to && at < doc.length && doc.text[at] != '\n' && at > r.from) --at;
  return at;
}

static bool row_shows(uint32_t row) {
  int32_t y = TOP;
  for (uint32_t i = top; i <= row; ++i) y += pace_of(i);
  return row >= top && y <= height - 8;
}

static void keep_in_view(void) {
  uint32_t row = row_of(doc.cursor);
  if (row < top) top = row;
  while (top < row && !row_shows(row)) ++top;
}

static void scroll(int32_t by) {
  int32_t to = (int32_t)top + by;
  top = to < 0 ? 0 : (uint32_t)to >= row_count ? row_count - 1 : (uint32_t)to;
  dirty = true;
}

/* ---- drawing ---- */

static void draw_row(uint32_t row, int32_t y, uint32_t from, uint32_t to) {
  row_t r = rows[row];
  int32_t x = column_x(), pace = pace_of(row), tall = row < heads ? 29 : pace;
  if (to > from && to > r.from && from <= r.to) { /* the selection under it */
    int32_t a = from <= r.from ? 0 : x_of(row, from);
    int32_t b = to > r.to ? x_of(row, r.to) + 5 : x_of(row, to);
    ui_fill(&frame, (ui_box_t){x + a, y, b - a, pace}, UI_PICK);
  }
  for (uint32_t at = r.from; at < r.to;) { /* a label holds 127 bytes */
    char part[GEMOS_DRAW_TEXT_BYTES];
    uint32_t n = r.to - at;
    if (n > sizeof(part) - 1) {
      n = sizeof(part) - 1;
      while (n && ((uint8_t)doc.text[at + n] & 0xc0U) == 0x80U) --n;
    }
    memcpy(part, doc.text + at, n);
    part[n] = '\0';
    ui_label(&frame, (ui_box_t){x + x_of(row, at), y, width - x - 4, tall}, size_of(row), UI_INK, part);
    at += n;
  }
  if (doc.cursor >= r.from && row_of(doc.cursor) == row && !finding) {
    int32_t h = row < heads ? 24 : 18, left = x + x_of(row, doc.cursor) - 1;
    ui_round(&frame, (ui_box_t){left, y + (tall - h) / 2, 2, h}, 1, UI_ACCENT);
  }
}

static ui_box_t save_box(void) {
  int32_t w = ui_button_width(T("Save"));
  return (ui_box_t){width - GEMOS_WINDOW_BUTTONS - 27 - w, 6, w, UI_CONTROL_HEIGHT};
}

static ui_box_t find_box(void) {
  int32_t right = save_box().x - 8;
  int32_t w = min(200, right - 16);
  return (ui_box_t){right - w, 6, w, UI_CONTROL_HEIGHT};
}

static void render(void) {
  char name[64];
  uint32_t from = 0, to = 0;
  bool changed = utextedit_document_modified(&doc);
  frame.count = 0;
  ui_fill(&frame, (ui_box_t){0, 0, width, height}, UI_PAPER);
  (void)utextedit_document_selection(&doc, &from, &to);
  int32_t y = TOP;
  for (uint32_t row = top; row < row_count && y + pace_of(row) <= height - 8; y += pace_of(row++))
    draw_row(row, y, from, to);
  if (path[0]) ui_stem(path, name, sizeof(name));
  else strcpy(name, T("Untitled"));
  int32_t room = (finding ? find_box().x : save_box().x) - 20 - 24;
  int32_t w = min(ui_width(name, UI_STRONG), room);
  if (room > 10) ui_label(&frame, (ui_box_t){20, 0, room, GEMOS_WINDOW_BAR}, UI_STRONG, UI_MUTED, name);
  if (changed && room > 10) ui_round(&frame, (ui_box_t){20 + w + 7, 17, 6, 6}, 3, UI_ACCENT);
  if (finding)
    ui_field(&frame, find_box(), GEMOS_LOOK_SEARCH | GEMOS_LOOK_FOCUS | (find_fresh && find_length ? GEMOS_LOOK_CHOSEN : 0), find);
  if (changed) ui_button(&frame, save_box(), GEMOS_LOOK_MAIN, T("Save"));
  ui_note(&frame, width, height, note, note_error);
  if (ui_show(window, &frame) < 0) gemos_exit(3);
}

/* ---- files ---- */

static const char *reason(int32_t error) {
  switch (error) {
  case GEMOS_ERR_DENIED: return T("This belongs to GemOS and stays");
  case GEMOS_ERR_NOENT: return T("It is not there any more");
  case GEMOS_ERR_TOO_BIG: return T("The disk is full");
  default: return T("That did not work");
  }
}

static bool open_file(const char *from, bool may_miss) {
  int32_t length = gemos_file_read(from, file, sizeof(file));
  uint32_t kept = 0, changed = 0;
  if (length == GEMOS_ERR_NOENT && may_miss) length = 0;
  if (length < 0) { say(reason(length), true); return false; }
  if ((uint32_t)length > UTEXTEDIT_DOC_MAX) { say(T("This text is larger than 128 KB"), true); return false; }
  for (int32_t i = 0; i < length; ++i)
    if (!file[i]) { say(T("This is not a text"), true); return false; }
  for (uint32_t i = 0; i < (uint32_t)length;) {
    uint32_t cp;
    size_t n = gemos_utf8_decode(file + i, (uint32_t)length - i, &cp);
    if (!n) { doc.text[kept++] = '?'; ++i; ++changed; continue; }
    if (cp == '\r' && i + 1U < (uint32_t)length && file[i + 1U] == '\n') ++changed;
    else if (cp == '\t') { doc.text[kept++] = ' '; ++changed; }
    else if (cp != '\n' && !gemos_utf8_printable(cp)) { doc.text[kept++] = '?'; ++changed; }
    else for (size_t j = 0; j < n; ++j) doc.text[kept++] = file[i + j];
    i += n;
  }
  utextedit_document_loaded(&doc, kept);
  if (changed) {
    utextedit_document_mark_unsaved(&doc);
    say(T("Some characters were changed to fit"), false);
  }
  strncpy(path, from, sizeof(path) - 1);
  top = 0;
  laid = false;
  dirty = true;
  return true;
}

static bool save_to(const char *to) {
  int32_t result = gemos_file_write(to, doc.text, doc.length);
  if (result < 0) { say(reason(result), true); return false; }
  if (to != path) strncpy(path, to, sizeof(path) - 1);
  utextedit_document_mark_saved(&doc);
  char line[160] = "[EDITOR] Saved ";
  strcpy(line + strlen(line), path);
  strcpy(line + strlen(line), "\n");
  (void)gemos_debug_write(line, strlen(line));
  say("", false);
  return true;
}

static void carry_on(void) { /* the text is safe, or is not wanted */
  next_t what = next;
  next = NEXT_NONE;
  if (what == NEXT_CLOSE) done = true;
  if (what == NEXT_NEW) {
    utextedit_document_reset(&doc);
    path[0] = '\0';
    top = 0;
    laid = false;
    say("", false);
  }
  if (what == NEXT_OPEN) {
    sheet = SHEET_OPEN;
    ui_ask_path(window, GEMOS_SHEET_OPEN, path[0] ? path : GEMOS_HOME_PATH, ".txt.gemtext");
  }
}

static void request(next_t what) {
  next = what;
  if (!utextedit_document_modified(&doc)) { carry_on(); return; }
  char name[64];
  if (path[0]) ui_stem(path, name, sizeof(name));
  else strcpy(name, T("Untitled"));
  sheet = SHEET_UNSAVED;
  ui_ask_unsaved(window, name);
}

static void save_as(void) {
  char name[128] = GEMOS_HOME_PATH "/"; /* a new text is called by its title */
  size_t n = strlen(name), from = n;
  for (uint32_t i = 0; i < doc.length && doc.text[i] != '\n' && n < from + 40; ++i)
    if (doc.text[i] != '/') name[n++] = doc.text[i];
  n = gemos_utf8_prefix(name, n, from + 36);
  name[n] = '\0';
  sheet = SHEET_SAVE;
  ui_ask_path(window, GEMOS_SHEET_SAVE, path[0] ? path : name, ".txt");
}

static void save(void) {
  if (!path[0]) save_as();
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
  if (was == SHEET_OPEN) (void)open_file(chosen, false);
  else if (was == SHEET_SAVE) {
    if (save_to(chosen)) carry_on();
    else next = NEXT_NONE;
  }
}

/* ---- keys ---- */

static void edited(int changed) {
  wanted_x = -1;
  if (!changed) return;
  laid = false;
  dirty = true;
  if (!note_error || note[0]) note = "";
}

static void typed(int changed) {
  if (!changed) say(T("A text holds 128 KB and this one is full"), true);
  edited(changed);
}

static void moved(int changed) {
  wanted_x = -1;
  if (changed) dirty = true;
}

static void move_rows(int32_t by, int extend) {
  uint32_t row = row_of(doc.cursor);
  if (wanted_x < 0) wanted_x = x_of(row, doc.cursor);
  int32_t to = (int32_t)row + by, x = wanted_x;
  if (to < 0) { to = 0; x = 0; }
  if (to >= (int32_t)row_count) { to = (int32_t)row_count - 1; x = 8192; }
  (void)utextedit_document_move_to(&doc, offset_at((uint32_t)to, x), extend);
  dirty = true;
}

static uint32_t page(void) {
  int32_t n = (height - TOP - 8) / PACE - 1;
  return n > 1 ? (uint32_t)n : 1;
}

static bool copy(void) {
  uint32_t from, to;
  if (!utextedit_document_selection(&doc, &from, &to)) return false;
  return gemos_syscall2(SYS_clipboard_put, (uintptr_t)(doc.text + from), to - from) == GEMOS_OK;
}

static void paste(void) {
  int32_t length = gemos_syscall2(SYS_clipboard_get, (uintptr_t)file, sizeof(file));
  if (length > 0) typed(utextedit_document_insert(&doc, file, (uint32_t)length));
}

static void find_next(void) {
  if (!find_length) { finding = find_fresh = true; dirty = true; return; }
  if (!utextedit_document_find(&doc, find, doc.cursor)) say(T("Nothing like that here"), false);
  else { note = ""; moved(1); }
}

static void find_key(const gemos_console_event_t *event) {
  uint32_t key = event->character;
  dirty = true;
  if (key == GEMOS_KEY_ESC) { finding = false; note = ""; return; }
  if (key == GEMOS_KEY_ENTER) { finding = false; find_next(); return; }
  if (key == GEMOS_KEY_BACKSPACE) find_length = find_fresh ? 0 : gemos_utf8_prev(find, find_length);
  else if (gemos_utf8_printable(key) && !(event->modifiers & (GEMOS_KEYMOD_CTRL | GEMOS_KEYMOD_ALT))) {
    char bytes[4];
    size_t n = gemos_utf8_encode(key, bytes);
    if (find_fresh) find_length = 0;
    if (find_length + n < sizeof(find)) { memcpy(find + find_length, bytes, n); find_length += n; }
  } else return;
  find[find_length] = '\0';
  find_fresh = false;
}

static void command(uint32_t key, bool shift) {
  switch (key | 32U) {
  case 'n': request(NEXT_NEW); break;
  case 'o': request(NEXT_OPEN); break;
  case 's': if (shift) save_as(); else save(); break;
  case 'q': request(NEXT_CLOSE); break;
  case 'a': utextedit_document_select_all(&doc); dirty = true; break;
  case 'c': (void)copy(); break;
  case 'x': if (copy()) edited(utextedit_document_insert(&doc, "", 0)); break;
  case 'v': paste(); break;
  case 'z': edited(shift ? utextedit_document_redo(&doc) : utextedit_document_undo(&doc)); break;
  case 'y': edited(utextedit_document_redo(&doc)); break;
  case 'f': finding = find_fresh = true; dirty = true; break;
  case 'g': find_next(); break;
  }
}

static void handle_key(const gemos_console_event_t *event) {
  uint32_t key = event->character;
  int extend = (event->modifiers & GEMOS_KEYMOD_SHIFT) != 0, control = (event->modifiers & GEMOS_KEYMOD_CTRL) != 0;
  if (finding && !(control && (key | 32U) == 'g')) { find_key(event); return; }
  if (control && key > 32 && key < 0x80U) { command(key, extend); return; }
  switch (key) {
  case GEMOS_KEY_ESC:
    if (note[0]) say("", false);
    else if (utextedit_document_clear_selection(&doc)) dirty = true;
    else request(NEXT_CLOSE);
    return;
  case GEMOS_KEY_BACKSPACE: edited(utextedit_document_backspace(&doc)); return;
  case GEMOS_KEY_DELETE: edited(utextedit_document_delete(&doc)); return;
  case GEMOS_KEY_ENTER: typed(utextedit_document_type(&doc, '\n')); return;
  case '\t': typed(utextedit_document_insert(&doc, "    ", 4)); return;
  case GEMOS_KEY_LEFT:
    moved(control ? utextedit_document_move_word_left(&doc, extend) : utextedit_document_move_left(&doc, extend)); return;
  case GEMOS_KEY_RIGHT:
    moved(control ? utextedit_document_move_word_right(&doc, extend) : utextedit_document_move_right(&doc, extend)); return;
  case GEMOS_KEY_HOME:
    moved(control ? utextedit_document_move_start(&doc, extend) :
                    utextedit_document_move_to(&doc, rows[row_of(doc.cursor)].from, extend)); return;
  case GEMOS_KEY_END:
    moved(control ? utextedit_document_move_finish(&doc, extend) :
                    utextedit_document_move_to(&doc, offset_at(row_of(doc.cursor), 8192), extend)); return;
  case GEMOS_KEY_UP: move_rows(-1, extend); return;
  case GEMOS_KEY_DOWN: move_rows(1, extend); return;
  case GEMOS_KEY_PAGE_UP: move_rows(-(int32_t)page(), extend); return;
  case GEMOS_KEY_PAGE_DOWN: move_rows((int32_t)page(), extend); return;
  default:
    if (gemos_utf8_printable(key) && !control) typed(utextedit_document_type(&doc, key));
  }
}

/* ---- pointer ---- */

static uint32_t offset_under(int32_t x, int32_t y) {
  uint32_t row = top;
  int32_t at = TOP;
  if (y < TOP && top && dragging) { scroll(-1); row = top; }
  else while (row + 1 < row_count && y >= at + pace_of(row)) at += pace_of(row++);
  if (dragging && y > height - 8 && row >= top) scroll(1);
  return offset_at(row, x - column_x());
}

static void press(int32_t x, int32_t y, uint32_t ms) {
  if (utextedit_document_modified(&doc) && ui_in(save_box(), x, y)) { save(); return; }
  if (finding && ui_in(find_box(), x, y)) { find_fresh = false; dirty = true; return; }
  if (finding) { finding = false; dirty = true; }
  if (y < GEMOS_WINDOW_BAR) return;
  note = "";
  uint32_t at = offset_under(x, y);
  bool twice = at == pressed_offset && ms - pressed_at < 450U && x - pressed_x < 5 && pressed_x - x < 5 &&
               y - pressed_y < 5 && pressed_y - y < 5;
  pressed_at = ms;
  pressed_offset = at;
  pressed_x = x;
  pressed_y = y;
  utextedit_document_break_typing(&doc);
  (void)utextedit_document_move_to(&doc, at, 0);
  if (twice) { utextedit_document_select_word(&doc); pressed_at = 0; }
  else dragging = true;
  moved(1);
}

static void handle(const gemos_console_event_t *event) {
  int32_t x = (int32_t)event->key_code, y = (int32_t)event->character;
  switch (event->type) {
  case GEMOS_CONSOLE_EVENT_KEY: handle_key(event); break;
  case GEMOS_CONSOLE_EVENT_CLOSE_REQUEST: request(NEXT_CLOSE); break;
  case GEMOS_WINDOW_RESIZE: width = x; height = y; laid = false; dirty = true; break;
  case GEMOS_WINDOW_LEFT_PRESS: press(x, y, event->modifiers); break;
  case GEMOS_WINDOW_POINTER_MOVE:
    if (dragging && utextedit_document_move_to(&doc, offset_under(x, y), 1)) dirty = true;
    break;
  case GEMOS_WINDOW_LEFT_RELEASE: dragging = false; break;
  case GEMOS_WINDOW_ANSWER: answered(event->key_code); break;
  case GEMOS_WINDOW_MENU_ACTION: command(event->key_code == 'a' ? 's' : event->key_code, event->key_code == 'a'); break;
  default: break;
  }
}

/* argv[1], when given, is the file to open (Files passes it). One that does
 * not exist yet gives an empty text that is saved there. */
int main(int argc, char **argv) {
  static const gemos_window_menu_t commands = {.count = 5, .items = {
      {'n', T("New text")}, {'o', T("Open")}, {'s', T("Save")}, {'a', T("Save as")}, {'f', T("Search")}}};
  window = ui_open(T("Editor"), WIDTH, HEIGHT, GEMOS_ICON_TEXT);
  if (window < 0) return 1;
  (void)ui_actions(window, &commands);
  utextedit_document_init(&doc);
  if (argc > 1 && argv[1][0]) (void)open_file(argv[1], true);
  for (;;) {
    if (done) return 0;
    if (!laid) lay_out();
    if (!row_count) return 4;
    if (dirty) {
      if (!dragging) keep_in_view();
      render();
      dirty = false;
    }
    gemos_console_event_t event;
    int32_t ready = gemos_console_wait_event(window, &event, GEMOS_WAIT_FOREVER);
    while (ready == 1 && !done) {
      handle(&event);
      if (!laid) lay_out();
      ready = gemos_console_poll_event(window, &event);
    }
    if (ready < 0) return 2;
  }
}
