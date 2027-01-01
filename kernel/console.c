#include "console.h"
#include "ui/ui_scale.h"
#include "scheduler.h"
#include "memory/paging.h"

#include "../drivers/keyboard.h"
#include "../drivers/serial.h"
#include "app/app.h"
#include "gfx/font/font.h"
#include "gfx/icons.h"
#include "gfx/primitives.h"
#include "gui/window/window.h"
#include "fs/gemfs.h"
#include "gui/user_draw.h"
#include "gui/wm/wm.h"
#include "include/gui_loop.h"
#include "include/heap.h"
#include "process.h"
#include "gui/sheet.h"
#include "ui/palette.h"
#include "ui/menu.h"
#include "ui/theme.h"
#include "../include/gemos/syscall_abi.h"

#include <gemos/utf8.h>
#include <stddef.h>
#include <string.h>

#define CONSOLE_MAX_SESSIONS 8
#define CONSOLE_MIN_COLS 32U
#define CONSOLE_MIN_ROWS 8U
#define CONSOLE_MAX_COLS GEMOS_CONSOLE_MAX_COLS
#define CONSOLE_MAX_ROWS GEMOS_CONSOLE_MAX_ROWS
/* console_write's lines wrap at this column at the latest */
#define CONSOLE_LEGACY_COLS 96U
#define CONSOLE_SCROLLBACK_LINES 256U
#define CONSOLE_INPUT_QUEUE_SIZE 64U
#define CONSOLE_FONT_SIZE 13
#define CONSOLE_LINE_HEIGHT 18
#define CONSOLE_CHAR_WIDTH 8
#define CONSOLE_PADDING 8
#define CONSOLE_BG_COLOR UI_NIGHT
#define CONSOLE_TEXT_COLOR UI_NIGHT_INK
#define CONSOLE_ACCENT_COLOR UI_NIGHT_ACCENT
#define CONSOLE_DIM_COLOR UI_NIGHT_MUTED
#define CONSOLE_STATUS_COLOR UI_NIGHT_INK
#define CONSOLE_ERROR_COLOR UI_NIGHT_ERROR
#define CONSOLE_SELECTED_BG UI_NIGHT_PICK
/* Graphics windows are never resized smaller than this frame */
#define CONSOLE_WINDOW_MIN_WIDTH 320
#define CONSOLE_WINDOW_MIN_HEIGHT 200

typedef enum {
  CONSOLE_RENDER_LEGACY = 0,
  CONSOLE_RENDER_SURFACE = 1,
} console_render_mode_t;

typedef enum {
  CONSOLE_CLOSE_NONE = 0,
  CONSOLE_CLOSE_REAP = 1,
} console_close_reason_t;

typedef struct {
  int in_use;
  uint32_t handle;
  uint32_t owner_pid;
  uint32_t cols;
  uint32_t rows;
  uint32_t flags;
  console_render_mode_t render_mode;
  console_close_reason_t close_reason;
  uint32_t dirty;
  gemos_draw_command_t *commands; /* command-list windows */
  uint32_t command_count;
  gemos_window_menu_t *actions;
  char answer[128]; /* the file chosen in Open or Save as */
  uint32_t *pixels;
  uint32_t pixel_width, pixel_height;
  window_t *window;
  char title[GEMOS_CONSOLE_MAX_TITLE + 1];
  uint16_t (*lines)[CONSOLE_LEGACY_COLS]; /* allocated on the first legacy write */
  char utf8[4];
  unsigned utf8_count;
  uint16_t line_lengths[CONSOLE_SCROLLBACK_LINES];
  uint16_t line_start;
  uint16_t line_count;
  uint16_t current_line;
  uint16_t cursor_col;
  uint32_t surface_cols;
  uint32_t surface_rows;
  uint32_t surface_cursor_row;
  uint32_t surface_cursor_col;
  uint32_t surface_cursor_visible;
  /* the frame last presented, on the heap: room for surface_capacity
   * cells, the most the window can show */
  gemos_console_cell_t *surface_cells;
  uint32_t surface_capacity;
  uint32_t capacity_cols; /* the largest frame taken */
  uint32_t capacity_rows;
  gemos_console_event_t input_queue[CONSOLE_INPUT_QUEUE_SIZE];
  uint32_t input_head;
  uint32_t input_tail;
} console_session_t;

static app_t console_window_app;
static console_session_t console_sessions[CONSOLE_MAX_SESSIONS];
static uint32_t next_console_handle = 1;

/* What the program shows changed: only its window's client area is drawn
 * again */
static void console_damage(const console_session_t *session) {
  const window_t *win = session->window;

  if (win != NULL) {
    kernel_damage(win->client_rect.x, win->client_rect.y, win->client_rect.w,
                  win->client_rect.h);
  }
}

static void console_reset_legacy_screen(console_session_t *session) {
  if (session == NULL) {
    return;
  }

  session->utf8_count = 0;
  memset(session->line_lengths, 0, sizeof(session->line_lengths));
  session->line_start = 0;
  session->line_count = 1;
  session->current_line = 0;
  session->cursor_col = 0;
}

static void console_reset_surface(console_session_t *session) {
  if (session == NULL) {
    return;
  }

  if (session->surface_cells != NULL) {
    memset(session->surface_cells, 0,
           session->surface_capacity * sizeof(*session->surface_cells));
  }
  session->surface_cols = session->cols;
  session->surface_rows = session->rows;
  session->surface_cursor_row = 0;
  session->surface_cursor_col = 0;
  session->surface_cursor_visible = 0;
}

static uint32_t console_clamp(uint32_t value, uint32_t min, uint32_t max) {
  if (value < min) {
    return min;
  }
  if (value > max) {
    return max;
  }
  return value;
}

static console_session_t *console_find_free_session(void) {
  for (size_t i = 0; i < CONSOLE_MAX_SESSIONS; ++i) {
    if (!console_sessions[i].in_use) {
      return &console_sessions[i];
    }
  }

  return NULL;
}

static console_session_t *console_find_by_pid(uint32_t owner_pid) {
  for (size_t i = 0; i < CONSOLE_MAX_SESSIONS; ++i) {
    if (console_sessions[i].in_use && console_sessions[i].owner_pid == owner_pid) {
      return &console_sessions[i];
    }
  }

  return NULL;
}

static console_session_t *console_find_owned(uint32_t owner_pid, int handle) {
  if (handle <= 0) {
    return NULL;
  }

  for (size_t i = 0; i < CONSOLE_MAX_SESSIONS; ++i) {
    if (console_sessions[i].in_use && console_sessions[i].owner_pid == owner_pid &&
        console_sessions[i].handle == (uint32_t)handle) {
      return &console_sessions[i];
    }
  }

  return NULL;
}

static uint16_t console_line_slot(const console_session_t *session,
                                  uint16_t logical_index) {
  return (uint16_t)((session->line_start + logical_index) %
                    CONSOLE_SCROLLBACK_LINES);
}

static void console_advance_line(console_session_t *session) {
  uint16_t next_index;
  uint16_t slot;

  if (session->line_count < CONSOLE_SCROLLBACK_LINES) {
    next_index = session->line_count;
    session->line_count++;
  } else {
    session->line_start =
        (uint16_t)((session->line_start + 1U) % CONSOLE_SCROLLBACK_LINES);
    next_index = (uint16_t)(CONSOLE_SCROLLBACK_LINES - 1U);
  }

  session->current_line = next_index;
  session->cursor_col = 0;
  slot = console_line_slot(session, next_index);
  session->line_lengths[slot] = 0;
}

static void console_append_char(console_session_t *session, uint32_t ch) {
  uint16_t slot;

  if (session == NULL) {
    return;
  }

  if (ch == '\r') {
    return;
  }
  if (ch == '\n') {
    console_advance_line(session);
    return;
  }
  if (ch == '\b') {
    if (session->cursor_col > 0) {
      slot = console_line_slot(session, session->current_line);
      session->cursor_col--;
      session->line_lengths[slot] = session->cursor_col;
    }
    return;
  }
  if (!gemos_utf8_printable(ch)) {
    return;
  }

  if (session->cursor_col >= session->cols ||
      session->cursor_col >= CONSOLE_LEGACY_COLS) {
    console_advance_line(session);
  }

  slot = console_line_slot(session, session->current_line);
  session->lines[slot][session->cursor_col] = ch <= 0xffffU ? ch : GEMOS_REPLACEMENT;
  session->cursor_col++;
  session->line_lengths[slot] = session->cursor_col;
}

static int console_push_event(console_session_t *session,
                              gemos_console_event_t event) {
  uint32_t next_head;

  if (session == NULL) {
    return 0;
  }

  if ((event.type == GEMOS_WINDOW_POINTER_MOVE ||
       event.type == GEMOS_WINDOW_RESIZE ||
       event.type == GEMOS_WINDOW_FS_CHANGED) &&
      session->input_head != session->input_tail) {
    uint32_t last = (session->input_head + CONSOLE_INPUT_QUEUE_SIZE - 1U) %
                    CONSOLE_INPUT_QUEUE_SIZE;
    if (session->input_queue[last].type == event.type) {
      session->input_queue[last] = event;
      return 1;
    }
  }
  next_head = (session->input_head + 1U) % CONSOLE_INPUT_QUEUE_SIZE;
  if (next_head == session->input_tail) {
    return 0;
  }

  session->input_queue[session->input_head] = event;
  session->input_head = next_head;
  process_wake(session->owner_pid);  /* it may sleep in wait_event */
  return 1;
}

static int console_pop_event(console_session_t *session,
                             gemos_console_event_t *event) {
  if (session == NULL || event == NULL) {
    return 0;
  }
  if (session->input_head == session->input_tail) {
    return 0;
  }

  *event = session->input_queue[session->input_tail];
  session->input_tail = (session->input_tail + 1U) % CONSOLE_INPUT_QUEUE_SIZE;
  return 1;
}

static void console_release_session(console_session_t *session) {
  if (session == NULL) {
    return;
  }

  if (session->actions) kfree(session->actions);
  if (session->commands) {
    kfree(session->commands);
  }
  if (session->pixels) {
    kfree(session->pixels);
  }
  if (session->surface_cells) {
    kfree(session->surface_cells);
  }
  if (session->lines) kfree(session->lines);
  memset(session, 0, sizeof(*session));
}

static uint32_t console_style_color(uint8_t style) {
  switch (style) {
  case GEMOS_CONSOLE_STYLE_DIM:
    return CONSOLE_DIM_COLOR;
  case GEMOS_CONSOLE_STYLE_ACCENT:
    return CONSOLE_ACCENT_COLOR;
  case GEMOS_CONSOLE_STYLE_STATUS:
    return CONSOLE_STATUS_COLOR;
  case GEMOS_CONSOLE_STYLE_ERROR:
    return CONSOLE_ERROR_COLOR;
  default:
    return CONSOLE_TEXT_COLOR;
  }
}

static uint16_t console_surface_slot(const console_session_t *session,
                                     uint32_t row, uint32_t col) {
  return (uint16_t)(row * session->surface_cols + col);
}

/* One scalar per cell in the fixed-width grid. */
static void console_draw_cell(window_t *win, int x, int y, uint32_t col,
                              uint32_t ch, uint32_t color) {
  if (ch == ' ' || !gemos_utf8_printable(ch)) return;
  font_draw_cell(&win->ctx, x + (int)(col * CONSOLE_CHAR_WIDTH), y,
                 CONSOLE_CHAR_WIDTH, ch, CONSOLE_FONT_SIZE, color);
}

static void console_render_legacy(window_t *win, const console_session_t *session) {
  uint32_t visible_lines;
  uint32_t first_logical;
  int x;
  int y;

  gfx_fill_rect(&win->ctx, win->client_rect.x, win->client_rect.y,
                win->client_rect.w, win->client_rect.h, CONSOLE_BG_COLOR);

  visible_lines = session->rows;
  if ((uint32_t)(win->client_rect.h / CONSOLE_LINE_HEIGHT) < visible_lines) {
    visible_lines = (uint32_t)(win->client_rect.h / CONSOLE_LINE_HEIGHT);
  }
  if (visible_lines == 0 || !session->lines) {
    return;
  }

  first_logical = 0;
  if (session->line_count > visible_lines) {
    first_logical = session->line_count - visible_lines;
  }

  x = win->client_rect.x + CONSOLE_PADDING;
  y = win->client_rect.y + CONSOLE_PADDING;
  for (uint32_t i = 0; i < visible_lines && first_logical + i < session->line_count;
       ++i) {
    if (!font_line_visible(&win->ctx, y, CONSOLE_FONT_SIZE)) {
      y += CONSOLE_LINE_HEIGHT;
      continue;
    }
    uint16_t slot = console_line_slot(session, (uint16_t)(first_logical + i));
    const uint16_t *line = session->lines[slot];

    for (uint32_t col = 0; col < session->cols && col < session->line_lengths[slot]; ++col) {
      console_draw_cell(win, x, y, col, line[col], CONSOLE_TEXT_COLOR);
    }
    y += CONSOLE_LINE_HEIGHT;
  }
}

static void console_render_surface(window_t *win,
                                   const console_session_t *session) {
  uint32_t visible_rows;
  uint32_t visible_cols;
  int x;
  int y;

  gfx_fill_rect(&win->ctx, win->client_rect.x, win->client_rect.y,
                win->client_rect.w, win->client_rect.h, CONSOLE_BG_COLOR);

  if (session->surface_cols == 0 || session->surface_rows == 0) {
    return;
  }

  visible_rows = session->surface_rows;
  visible_cols = session->surface_cols;

  if ((uint32_t)(win->client_rect.h / CONSOLE_LINE_HEIGHT) < visible_rows) {
    visible_rows = (uint32_t)(win->client_rect.h / CONSOLE_LINE_HEIGHT);
  }
  if ((uint32_t)(win->client_rect.w / CONSOLE_CHAR_WIDTH) < visible_cols) {
    visible_cols = (uint32_t)(win->client_rect.w / CONSOLE_CHAR_WIDTH);
  }
  if (visible_rows == 0 || visible_cols == 0) {
    return;
  }

  x = win->client_rect.x + CONSOLE_PADDING;
  y = win->client_rect.y + CONSOLE_PADDING;

  rect_t clip = win->ctx.clip_rect;
  for (uint32_t row = 0; row < visible_rows; ++row) {
    bool text_visible = font_line_visible(&win->ctx, y, CONSOLE_FONT_SIZE);
    bool row_visible = y * ui_scale < clip.y + clip.h &&
                       (y + CONSOLE_LINE_HEIGHT) * ui_scale > clip.y;
    if (!text_visible && !row_visible) {
      y += CONSOLE_LINE_HEIGHT;
      continue;
    }
    for (uint32_t col = 0; col < visible_cols; ++col) {
      const gemos_console_cell_t *cell =
          &session->surface_cells[console_surface_slot(session, row, col)];

      if (cell->style == GEMOS_CONSOLE_STYLE_SELECTED) {
        gfx_fill_rect(&win->ctx, x + (int)(col * CONSOLE_CHAR_WIDTH), y,
                      CONSOLE_CHAR_WIDTH, CONSOLE_LINE_HEIGHT,
                      CONSOLE_SELECTED_BG);
      }
      uint32_t cp = (session->flags & GEMOS_CONSOLE_FLAG_UNICODE) && cell->flags
                    ? cell->flags : (uint8_t)cell->ch;
      if (text_visible) {
        console_draw_cell(win, x, y, col, cp, console_style_color(cell->style));
      }
    }

    if (session->surface_cursor_visible &&
        row == session->surface_cursor_row &&
        session->surface_cursor_col < visible_cols) {
      int cursor_x = x + (int)(session->surface_cursor_col * CONSOLE_CHAR_WIDTH);
      gfx_fill_rect(&win->ctx, cursor_x, y + CONSOLE_LINE_HEIGHT - 3,
                    CONSOLE_CHAR_WIDTH - 1, 2, CONSOLE_ACCENT_COLOR);
    }

    y += CONSOLE_LINE_HEIGHT;
  }
}

static void console_render_canvas(window_t *win, const console_session_t *session) {
  gfx_context_t *ctx = &win->ctx;
  rect_t client = win->client_rect;
  int width = (int)session->pixel_width;
  int height = (int)session->pixel_height;

  if (client.w > width)
    gfx_fill_rect(ctx, client.x + width, client.y, client.w - width, client.h, UI_PAPER);
  if (client.h > height)
    gfx_fill_rect(ctx, client.x, client.y + height, client.w, client.h - height, UI_PAPER);

  int scale = (int)ui_scale;
  rect_t image = {client.x * scale, client.y * scale, width * scale, height * scale};
  rect_t clip;
  if (!rect_intersect(&image, &ctx->clip_rect, &clip)) return;

  for (int y = clip.y; y < clip.y + clip.h; ++y) {
    const uint32_t *src = session->pixels +
        ((y - image.y) / scale) * width;
    uint32_t *dst = ctx->framebuffer + y * (ctx->pitch / 4U) + clip.x;
    if (scale == 1) {
      memcpy(dst, src + clip.x - image.x, (size_t)clip.w * 4U);
    } else {
      for (int x = 0; x < clip.w; ++x)
        dst[x] = src[(clip.x + x - image.x) / scale];
    }
  }
}

static void console_render(window_t *win) {
  console_session_t *session = (console_session_t *)win->user_data;

  if (session == NULL) {
    return;
  }

  if (session->commands) {
    user_draw_render(win, session->commands, session->command_count, session->pixels,
                     session->pixel_width, session->pixel_height);
  } else if (session->pixels) {
    console_render_canvas(win, session);
  } else if (session->render_mode == CONSOLE_RENDER_SURFACE) {
    console_render_surface(win, session);
  } else {
    console_render_legacy(win, session);
  }
}

/* The cells that fit a client area of w x h logical pixels */
static uint32_t console_fit_cols(int w) {
  int cols = (w - 2 * CONSOLE_PADDING) / CONSOLE_CHAR_WIDTH;
  return cols > 0 ? (uint32_t)cols : 0U;
}

static uint32_t console_fit_rows(int h) {
  int rows = (h - 2 * CONSOLE_PADDING) / CONSOLE_LINE_HEIGHT;
  return rows > 0 ? (uint32_t)rows : 0U;
}

/* A graphics window gets its client size in pixels, a resizable text
 * console the cells that fit, when they change. */
static void console_window_resized(console_session_t *session) {
  rect_t client = session->window->client_rect;
  uint32_t cols;
  uint32_t rows;

  if (session->commands || session->pixels) {
    console_push_event(session, (gemos_console_event_t){
        GEMOS_WINDOW_RESIZE, (uint32_t)client.w, (uint32_t)client.h, 0});
    return;
  }
  if (!(session->flags & GEMOS_CONSOLE_FLAG_RESIZABLE)) {
    return;
  }
  cols = console_clamp(console_fit_cols(client.w), GEMOS_CONSOLE_RESIZE_MIN_COLS,
                       session->capacity_cols);
  rows = console_clamp(console_fit_rows(client.h), GEMOS_CONSOLE_RESIZE_MIN_ROWS,
                       session->capacity_rows);
  if (cols == session->cols && rows == session->rows) {
    return;
  }
  session->cols = cols;
  session->rows = rows;
  console_push_event(session, (gemos_console_event_t){
      GEMOS_CONSOLE_EVENT_RESIZE, cols, rows, 0});
}

/* Floor division: a pointer left of or above the grid gives -1, not 0. */
static int32_t console_cell_index(int offset, int size) {
  return offset >= 0 ? offset / size : -((-offset + size - 1) / size);
}

/* The left button in a text console that asked for it, in grid cells. */
static void console_text_pointer(console_session_t *session, window_t *win,
                                 const event_t *event) {
  uint32_t type;

  if (!(session->flags & GEMOS_CONSOLE_FLAG_POINTER)) {
    return;
  }
  switch (event->type) {
  case EVENT_MOUSE_CLICK:
    if (event->data.mouse.button != MOUSE_BUTTON_LEFT) {
      return;
    }
    type = GEMOS_CONSOLE_EVENT_POINTER_PRESS;
    break;
  case EVENT_MOUSE_MOVE:
    if (!(event->data.mouse.buttons & MOUSE_BUTTON_LEFT)) {
      return;
    }
    type = GEMOS_CONSOLE_EVENT_POINTER_MOVE;
    break;
  case EVENT_MOUSE_RELEASE:
    type = GEMOS_CONSOLE_EVENT_POINTER_RELEASE;
    break;
  default:
    return;
  }
  int32_t col = console_cell_index(
      event->data.mouse.x - win->client_rect.x - CONSOLE_PADDING,
      CONSOLE_CHAR_WIDTH);
  int32_t row = console_cell_index(
      event->data.mouse.y - win->client_rect.y - CONSOLE_PADDING,
      CONSOLE_LINE_HEIGHT);
  console_push_event(session, (gemos_console_event_t){
      type, (uint32_t)col, (uint32_t)row, keyboard_held_modifiers()});
}

static void console_handle_event(window_t *win, event_t *event) {
  console_session_t *session = (console_session_t *)win->user_data;
  if (session == NULL || event == NULL) {
    return;
  }
  if (event->type == EVENT_KEY_PRESS || event->type == EVENT_KEY_RELEASE) {
    bool release = event->type == EVENT_KEY_RELEASE;
    uint32_t character = event->data.key.character;
    bool unicode = session->commands || session->pixels
        ? (session->flags & GEMOS_WINDOW_UNICODE) != 0
        : (session->flags & GEMOS_CONSOLE_FLAG_UNICODE) != 0;
    if (!unicode && character >= 0xa0U) character = 0;
    if (session->pixels || (!release && character != 0)) {
      uint32_t code = event->data.key.key_code;
      if (!session->pixels) code &= 0xffU;
      console_push_event(session, (gemos_console_event_t){
          release ? GEMOS_CANVAS_KEY_UP : GEMOS_CONSOLE_EVENT_KEY, code,
          character, event->data.key.modifiers});
    }
    return;
  }
  if (event->type == EVENT_WINDOW_RESIZE) {
    console_window_resized(session);
    return;
  }
  if (!session->commands && !session->pixels) {
    console_text_pointer(session, win, event);
    return;
  }

  uint32_t type;
  switch (event->type) {
  case EVENT_MOUSE_CLICK:
    type = event->data.mouse.button == MOUSE_BUTTON_RIGHT
               ? GEMOS_WINDOW_RIGHT_PRESS : GEMOS_WINDOW_LEFT_PRESS;
    break;
  case EVENT_MOUSE_MOVE: type = GEMOS_WINDOW_POINTER_MOVE; break;
  case EVENT_MOUSE_RELEASE: type = GEMOS_WINDOW_LEFT_RELEASE; break;
  default: return;
  }
  console_push_event(session, (gemos_console_event_t){
      type, (uint32_t)(event->data.mouse.x - win->client_rect.x),
      (uint32_t)(event->data.mouse.y - win->client_rect.y), event->data.mouse.time_ms});
}

static int console_request_close(window_t *win) {
  console_session_t *session = (console_session_t *)win->user_data;
  gemos_console_event_t console_event;

  if (session == NULL) {
    return 0;
  }

  console_event.type = GEMOS_CONSOLE_EVENT_CLOSE_REQUEST;
  console_event.key_code = 0U;
  console_event.character = 0U;
  console_event.modifiers = 0U;
  return console_push_event(session, console_event);
}

static void console_window_close(window_t *win) {
  console_session_t *session;

  if (win == NULL) {
    return;
  }

  session = (console_session_t *)win->user_data;
  win->user_data = NULL;
  if (session != NULL) {
    session->window = NULL;
    if (session->close_reason != CONSOLE_CLOSE_REAP &&
        !process_kill_pid(session->owner_pid, -1)) {
      serial_print("[CONSOLE] Close kill failed PID=");
      serial_print_dec(session->owner_pid);
      serial_print("\n");
    }
    console_release_session(session);
  }

  kfree(win);
}

/* GemFS hook: every graphical window learns that the tree changed. */
static void console_fs_changed(void) {
  for (int i = 0; i < CONSOLE_MAX_SESSIONS; ++i) {
    console_session_t *session = &console_sessions[i];
    if (session->in_use && (session->commands || session->pixels)) {
      console_push_event(session, (gemos_console_event_t){GEMOS_WINDOW_FS_CHANGED, 0, 0, 0});
    }
  }
}

void console_colors_changed(void) {
  for (int i = 0; i < CONSOLE_MAX_SESSIONS; ++i) {
    console_session_t *session = &console_sessions[i];
    if (session->in_use && (session->commands || session->pixels))
      console_push_event(session, (gemos_console_event_t){GEMOS_WINDOW_COLORS, 0, 0, 0});
  }
}

void console_init(void) {
  memset(console_sessions, 0, sizeof(console_sessions));
  next_console_handle = 1;

  memset(&console_window_app, 0, sizeof(console_window_app));
  console_window_app.name = "Console";
  console_window_app.icon = &icon_terminal;
  console_window_app.render = console_render;
  console_window_app.handle_event = console_handle_event;
  console_window_app.request_close = console_request_close;
  console_window_app.close = console_window_close;
  gemfs_set_change_hook(console_fs_changed);
}

static bool console_bar_control(window_t *win, int x, int y) {
  const console_session_t *session = win->user_data;
  return user_draw_hover(win, session->commands, session->command_count, x, y).w != 0;
}

static rect_t console_client_hover(window_t *win, int x, int y) {
  const console_session_t *session = win->user_data;
  return user_draw_hover(win, session->commands, session->command_count, x, y);
}

static int console_create_window(uint32_t owner_pid, const char *title,
                                 uint32_t cols, uint32_t rows, uint32_t flags,
                                 bool graphics, bool canvas) {
  console_session_t *session;
  window_t *win;
  int width;
  int height;

  if (owner_pid == 0) {
    return GEMOS_ERR_INVAL;
  }
  if (console_find_by_pid(owner_pid) != NULL) {
    return GEMOS_ERR_BUSY;
  }

  session = console_find_free_session();
  if (session == NULL) {
    return GEMOS_ERR_BUSY;
  }

  win = (window_t *)kalloc(sizeof(window_t));
  if (win == NULL) {
    return GEMOS_ERR_BUSY;
  }

  memset(session, 0, sizeof(*session));
  session->cols = console_clamp(cols, CONSOLE_MIN_COLS, CONSOLE_MAX_COLS);
  session->rows = console_clamp(rows, CONSOLE_MIN_ROWS, CONSOLE_MAX_ROWS);
  session->capacity_cols = session->cols;
  session->capacity_rows = session->rows;
  if (canvas) {
    size_t count = (size_t)cols * rows;
    session->pixels = kalloc(count * sizeof(*session->pixels));
    if (!session->pixels) {
      kfree(win);
      return GEMOS_ERR_NOMEM;
    }
    session->pixel_width = cols;
    session->pixel_height = rows;
    for (size_t i = 0; i < count; ++i)
      session->pixels[i] = ui_color(UI_PAPER);
  } else if (graphics) {
    session->commands = kalloc(GEMOS_DRAW_LIMIT * sizeof(*session->commands));
    if (!session->commands) {
      kfree(win);
      return GEMOS_ERR_BUSY;
    }
  } else {
    if (flags & GEMOS_CONSOLE_FLAG_RESIZABLE) {
      /* room for the grid of a window as large as the work area */
      rect_t work = wm_work_area();
      uint32_t fit_cols = console_fit_cols(work.w - 2 * WINDOW_BORDER_W);
      uint32_t fit_rows = console_fit_rows(work.h - WINDOW_TITLE_BAR_H -
                                           2 * WINDOW_BORDER_W);

      session->capacity_cols =
          console_clamp(fit_cols, session->cols, CONSOLE_MAX_COLS);
      session->capacity_rows =
          console_clamp(fit_rows, session->rows, CONSOLE_MAX_ROWS);
    }
    session->surface_capacity = session->capacity_cols * session->capacity_rows;
    session->surface_cells =
        kalloc(session->surface_capacity * sizeof(*session->surface_cells));
    if (!session->surface_cells) {
      kfree(win);
      memset(session, 0, sizeof(*session));
      return GEMOS_ERR_BUSY;
    }
  }
  session->in_use = 1;
  session->handle = next_console_handle++;
  session->owner_pid = owner_pid;
  session->flags = flags;
  session->window = win;
  session->render_mode = CONSOLE_RENDER_LEGACY;
  session->dirty = 1;
  session->input_head = 0;
  session->input_tail = 0;
  console_reset_legacy_screen(session);
  console_reset_surface(session);

  if (title != NULL && title[0] != '\0') {
    strncpy(session->title, title, GEMOS_CONSOLE_MAX_TITLE);
    session->title[GEMOS_CONSOLE_MAX_TITLE] = '\0';
  } else {
    strcpy(session->title, graphics ? "Application" : "User Terminal");
  }

  /* the padding goes all round the cells, inside the window's chrome */
  width = (int)(session->cols * CONSOLE_CHAR_WIDTH + (CONSOLE_PADDING * 2) +
                2 * WINDOW_BORDER_W);
  height = (int)(session->rows * CONSOLE_LINE_HEIGHT + (CONSOLE_PADDING * 2) +
                 WINDOW_TITLE_BAR_H + 2 * WINDOW_BORDER_W);

  if (graphics) {
    rect_t work = wm_work_area();
    width = (int)cols + 2 * WINDOW_BORDER_W;
    height = (int)rows + (flags & GEMOS_WINDOW_UNIFIED ? 0 : WINDOW_TITLE_BAR_H) + 2 * WINDOW_BORDER_W;
    width = width < work.w ? width : work.w;
    height = height < work.h ? height : work.h;
  }
  rect_t area = wm_work_area();
  window_init(win, (area.w - width) / 2, (area.h - height) / 2, width, height);
  window_set_title(win, session->title);
  if (graphics) {
    win->flags = canvas && (flags & GEMOS_CANVAS_FIXED_WINDOW)
                     ? WINDOW_FLAG_NO_RESIZE : WINDOW_FLAG_NONE;
    if (flags & GEMOS_WINDOW_UNIFIED) {
      win->flags |= WINDOW_FLAG_UNIFIED;
      win->bar_control = console_bar_control;
    }
    win->min_width = CONSOLE_WINDOW_MIN_WIDTH;
    win->min_height = CONSOLE_WINDOW_MIN_HEIGHT;
  } else if (flags & GEMOS_CONSOLE_FLAG_RESIZABLE) {
    win->flags = WINDOW_FLAG_NONE;
    win->min_width = (int)(GEMOS_CONSOLE_RESIZE_MIN_COLS * CONSOLE_CHAR_WIDTH +
                           CONSOLE_PADDING * 2 + 2 * WINDOW_BORDER_W);
    win->min_height = (int)(GEMOS_CONSOLE_RESIZE_MIN_ROWS * CONSOLE_LINE_HEIGHT +
                            CONSOLE_PADDING * 2 + WINDOW_TITLE_BAR_H +
                            2 * WINDOW_BORDER_W);
  } else {
    win->flags = WINDOW_FLAG_NO_RESIZE;
  }
  if (!graphics) win->flags |= WINDOW_FLAG_NIGHT;
  win->app = &console_window_app;
  if (graphics) win->client_hover = console_client_hover;
  if (graphics) {
    /* a program's own sign, not that of what it opens */
    uint32_t icon = flags & 0xffU;
    win->icon = icon == GEMOS_ICON_FOLDER ? &icon_files : icon == GEMOS_ICON_TEXT ? &icon_textedit :
                user_draw_icon(icon);
  } else if (strcmp(session->title, "About GemOS") == 0) {
    win->icon = &icon_about;
  }
  win->user_data = session;

  wm_add_window(win);
  if (graphics) {
    console_window_resized(session);
  }
  serial_print(graphics ? "[WINDOW] Opened PID=" : "[CONSOLE] Opened PID=");
  serial_print_dec(owner_pid);
  serial_print(" handle=");
  serial_print_dec(session->handle);
  serial_print(" x=");
  serial_print_dec((uint32_t)win->x);
  serial_print(" y=");
  serial_print_dec((uint32_t)win->y);
  serial_print(" w=");
  serial_print_dec((uint32_t)win->width);
  serial_print(" h=");
  serial_print_dec((uint32_t)win->height);
  serial_print("\n");
  return (int)session->handle;
}

int console_open(uint32_t owner_pid, const char *title, uint32_t cols,
                 uint32_t rows, uint32_t flags) {
  return console_create_window(owner_pid, title, cols, rows, flags, false, false);
}

int console_open_window(uint32_t owner_pid, const char *title,
                        uint32_t width, uint32_t height, uint32_t icon) {
  if (!width || !height || width > GEMOS_WINDOW_LIMIT || height > GEMOS_WINDOW_LIMIT) {
    return GEMOS_ERR_INVAL;
  }
  return console_create_window(owner_pid, title, width, height, icon, true, false);
}

int console_open_canvas(uint32_t owner_pid, const char *title, uint32_t width,
                        uint32_t height, uint32_t flags) {
  if (!width || !height || width > GEMOS_CANVAS_MAX_WIDTH ||
      height > GEMOS_CANVAS_MAX_HEIGHT) return GEMOS_ERR_INVAL;
  return console_create_window(owner_pid, title, width, height, flags, true, true);
}

int console_present_canvas(uint32_t owner_pid, int handle,
                           const gemos_canvas_update_t *update) {
  console_session_t *session = console_find_owned(owner_pid, handle);
  gemos_canvas_rect_t r = update->rect;
  if (!session || !session->pixels || r.x < 0 || r.y < 0 || r.w <= 0 ||
      r.h <= 0 || (uint32_t)r.x >= session->pixel_width ||
      (uint32_t)r.y >= session->pixel_height ||
      (uint32_t)r.w > session->pixel_width - (uint32_t)r.x ||
      (uint32_t)r.h > session->pixel_height - (uint32_t)r.y ||
      update->stride < (uint32_t)r.w || update->stride > GEMOS_CANVAS_MAX_WIDTH)
    return GEMOS_ERR_INVAL;

  /* Check the complete source first so a bad final page cannot publish
   * part of an update. Ring 0 cannot be preempted before the copy ends. */
  process_t *process = scheduler_get_current_process();
  size_t span = ((uint32_t)(r.h - 1) * update->stride + (uint32_t)r.w) * 4U;
  if (!process || !update->pixels ||
      !paging_is_user_range_mapped(process->as.page_directory,
                                   (uintptr_t)update->pixels, span, 0))
    return GEMOS_ERR_FAULT;
  for (int y = 0; y < r.h; ++y) {
    uint32_t *dst = session->pixels + (r.y + y) * session->pixel_width + r.x;
    memcpy(dst, update->pixels + y * update->stride, (size_t)r.w * 4U);
  }
  if (session->window->visible && !session->window->minimized) {
    rect_t client = session->window->client_rect;
    rect_t dirty = {client.x + r.x, client.y + r.y, r.w, r.h};
    rect_t clipped;
    if (!session->commands) {
      if (rect_intersect(&dirty, &client, &clipped))
        kernel_damage(clipped.x, clipped.y, clipped.w, clipped.h);
    }
    for (uint32_t i = 0; session->commands && i < session->command_count; ++i) {
      const gemos_draw_command_t *c = &session->commands[i];
      if (c->kind != GEMOS_DRAW_CANVAS) continue;
      rect_t part = {(int)(c->color & 0xffffU), (int)(c->color >> 16), c->w, c->h};
      rect_t changed = {r.x, r.y, r.w, r.h};
      if (rect_intersect(&changed, &part, &clipped))
        kernel_damage(client.x + c->x + clipped.x - part.x, client.y + c->y + clipped.y - part.y,
                      clipped.w, clipped.h);
    }
  }
  return GEMOS_OK;
}

int console_present_window(uint32_t owner_pid, int handle,
                           const gemos_draw_command_t *commands, uint32_t count) {
  console_session_t *session = console_find_owned(owner_pid, handle);
  if (!session || !session->commands || count > GEMOS_DRAW_LIMIT ||
      !user_draw_valid(commands, count)) {
    return GEMOS_ERR_INVAL;
  }
  memcpy(session->commands, commands, count * sizeof(*commands));
  session->command_count = count;
  console_damage(session);
  return GEMOS_OK;
}

/* Pixels for a window of drawing commands: GEMOS_DRAW_CANVAS shows them. */
int console_window_pixels(uint32_t owner_pid, int handle, uint32_t width, uint32_t height) {
  console_session_t *session = console_find_owned(owner_pid, handle);
  if (!session || !session->commands || !width || !height || width > GEMOS_CANVAS_MAX_WIDTH ||
      height > GEMOS_CANVAS_MAX_HEIGHT) return GEMOS_ERR_INVAL;
  uint32_t *pixels = kalloc((size_t)width * height * sizeof(*pixels));
  if (!pixels) return GEMOS_ERR_NOMEM;
  memset(pixels, 0xff, (size_t)width * height * sizeof(*pixels));
  if (session->pixels) kfree(session->pixels);
  session->pixels = pixels;
  session->pixel_width = width;
  session->pixel_height = height;
  return GEMOS_OK;
}

static void console_sheet_answer(window_t *owner, uint32_t answer, const char *path) {
  console_session_t *session = owner->user_data;
  if (!session) return;
  strcpy(session->answer, path);
  console_push_event(session, (gemos_console_event_t){GEMOS_WINDOW_ANSWER, answer, 0, 0});
}

int console_window_sheet(uint32_t owner_pid, int handle, const gemos_sheet_t *sheet) {
  console_session_t *session = console_find_owned(owner_pid, handle);
  if (!session || !session->window) return GEMOS_ERR_INVAL;
  menu_close_for_window(session->window);
  if (!sheet) { sheet_close(session->window); return GEMOS_OK; }
  if (sheet->kind > GEMOS_SHEET_SAVE || sheet->sign >= GEMOS_SIGN_COUNT) return GEMOS_ERR_INVAL;
  return sheet_open(session->window, sheet, console_sheet_answer);
}

const char *console_window_answer(uint32_t owner_pid, int handle) {
  console_session_t *session = console_find_owned(owner_pid, handle);
  return session ? session->answer : NULL;
}

int console_window_title(uint32_t owner_pid, int handle, const char *title) {
  console_session_t *session = console_find_owned(owner_pid, handle);
  if (!session || !session->window) return GEMOS_ERR_INVAL;
  window_set_title(session->window, title);
  window_t *win = session->window;
  kernel_damage(win->x, win->y, win->width, UI_BAR_HEIGHT);
  return GEMOS_OK;
}

static void console_menu_action(window_t *owner, uint32_t action) {
  console_push_event(owner->user_data,
                     (gemos_console_event_t){GEMOS_WINDOW_MENU_ACTION, action, 0, 0});
}

static bool console_action_labels_valid(const gemos_window_menu_t *menu) {
  if (menu->count > GEMOS_MENU_LIMIT) return false;
  for (uint32_t i = 0; i < menu->count; ++i) {
    if (!menu->items[i].action || !menu->items[i].label[0] ||
        menu->items[i].label[GEMOS_MENU_LABEL_BYTES - 1] != '\0') return false;
  }
  return true;
}

static void console_show_actions(window_t *owner, int x, int y) {
  console_session_t *session = owner->user_data;
  const gemos_window_menu_t *menu = session->actions;
  menu_context_item_t items[GEMOS_MENU_LIMIT];
  for (uint32_t i = 0; i < menu->count; ++i)
    items[i] = (menu_context_item_t){menu->items[i].label, menu->items[i].action};
  menu_show_context(owner, x, y, items, (int)menu->count, console_menu_action);
}

int console_window_actions(uint32_t owner_pid, int handle, const gemos_window_menu_t *menu) {
  console_session_t *session = console_find_owned(owner_pid, handle);
  if (!session || !session->window || !console_action_labels_valid(menu)) return GEMOS_ERR_INVAL;
  if (menu->count && !session->actions) {
    session->actions = kalloc(sizeof(*menu));
    if (!session->actions) return GEMOS_ERR_NOMEM;
  }
  menu_close_for_window(session->window);
  if (menu->count) *session->actions = *menu;
  window_t *win = session->window;
  win->show_actions = menu->count ? console_show_actions : NULL;
  kernel_damage(win->x, win->y, win->width, WINDOW_TITLE_BAR_H + WINDOW_BORDER_W);
  return GEMOS_OK;
}

int console_window_menu(uint32_t owner_pid, int handle, const gemos_window_menu_t *menu) {
  console_session_t *session = console_find_owned(owner_pid, handle);
  if (!session || (!session->commands && !session->pixels) || menu->count > GEMOS_MENU_LIMIT) {
    return GEMOS_ERR_INVAL;
  }
  if (menu->count == 0) {
    menu_close_for_window(session->window);
    return GEMOS_OK;
  }
  if (wm_get_focused_window() != session->window) {
    return GEMOS_ERR_BUSY;
  }
  rect_t client = session->window->client_rect;
  if (menu->x < 0 || menu->y < 0 || menu->x >= client.w || menu->y >= client.h) {
    return GEMOS_ERR_INVAL;
  }
  menu_context_item_t items[GEMOS_MENU_LIMIT];
  for (uint32_t i = 0; i < menu->count; ++i) {
    if (menu->items[i].label[GEMOS_MENU_LABEL_BYTES - 1] != '\0') {
      return GEMOS_ERR_INVAL;
    }
    items[i] = (menu_context_item_t){menu->items[i].label, menu->items[i].action};
  }
  menu_show_context(session->window, client.x + menu->x, client.y + menu->y,
                    items, (int)menu->count, console_menu_action);
  return GEMOS_OK;
}

#ifdef GEMOS_SELFTEST
bool console_test_contains(uint32_t owner_pid, const char *text) {
  console_session_t *session = console_find_by_pid(owner_pid);
  if (!session || !session->commands) {
    return false;
  }
  for (uint32_t i = 0; i < session->command_count; ++i) {
    const gemos_draw_command_t *command = &session->commands[i];
    if ((command->kind == GEMOS_DRAW_TEXT || command->kind == GEMOS_DRAW_LABEL) && strcmp(command->text, text) == 0) {
      return true;
    }
  }
  return false;
}

int console_test_event(uint32_t owner_pid, gemos_console_event_t event) {
  return console_push_event(console_find_by_pid(owner_pid), event);
}
#endif

/* A write can be split by syscall chunking or by the caller. Keep up to
 * three pending bytes and resume decoding with the next write. */
static void console_utf8_byte(console_session_t *session, uint8_t byte) {
  if (session->utf8_count && (byte & 0xc0U) != 0x80U) {
    session->utf8_count = 0;
    console_append_char(session, GEMOS_REPLACEMENT);
  }
  if (!session->utf8_count && byte < 0x80U) {
    console_append_char(session, byte);
    return;
  }
  session->utf8[session->utf8_count++] = (char)byte;
  unsigned length = gemos_utf8_length((uint8_t)session->utf8[0]);
  if (session->utf8_count < length) return;
  uint32_t cp;
  if (!gemos_utf8_decode(session->utf8, session->utf8_count, &cp)) cp = GEMOS_REPLACEMENT;
  session->utf8_count = 0;
  console_append_char(session, cp);
}

int console_write(uint32_t owner_pid, int handle, const char *buffer,
                  size_t length) {
  console_session_t *session = console_find_owned(owner_pid, handle);

  if (session == NULL || session->commands || session->pixels || buffer == NULL) {
    return GEMOS_ERR_INVAL;
  }
  if (length == 0) {
    return 0;
  }

  if (!session->lines) {
    session->lines = kalloc(CONSOLE_SCROLLBACK_LINES * sizeof(*session->lines));
    if (!session->lines) return GEMOS_ERR_NOMEM;
  }
  session->render_mode = CONSOLE_RENDER_LEGACY;

  for (size_t i = 0; i < length; ++i) {
    console_utf8_byte(session, (uint8_t)buffer[i]);
  }

  session->dirty = 1;
  console_damage(session);

  return (int)length;
}

int console_poll_event(uint32_t owner_pid, int handle,
                       gemos_console_event_t *event) {
  console_session_t *session = console_find_owned(owner_pid, handle);

  if (session == NULL || event == NULL) {
    return GEMOS_ERR_INVAL;
  }

  if (!console_pop_event(session, event)) {
    return 0;
  }

  return 1;
}

int console_clear(uint32_t owner_pid, int handle) {
  console_session_t *session = console_find_owned(owner_pid, handle);

  if (session == NULL || session->commands || session->pixels) {
    return GEMOS_ERR_INVAL;
  }

  console_reset_legacy_screen(session);
  console_reset_surface(session);
  session->dirty = 1;
  console_damage(session);
  return GEMOS_OK;
}

int console_present(uint32_t owner_pid, int handle,
                    const gemos_console_frame_t *frame,
                    const gemos_console_cell_t *cells) {
  console_session_t *session = console_find_owned(owner_pid, handle);
  size_t cell_count;

  if (session == NULL || session->commands || session->pixels || frame == NULL || cells == NULL) {
    return GEMOS_ERR_INVAL;
  }
  if (frame->cols == 0 || frame->rows == 0 ||
      frame->cols > CONSOLE_MAX_COLS || frame->rows > CONSOLE_MAX_ROWS) {
    return GEMOS_ERR_INVAL;
  }
  /* an older, larger frame is still taken after the window shrank */
  if (frame->cols > session->capacity_cols ||
      frame->rows > session->capacity_rows) {
    return GEMOS_ERR_INVAL;
  }
  if (frame->cursor_row >= frame->rows || frame->cursor_col >= frame->cols) {
    return GEMOS_ERR_INVAL;
  }

  cell_count = (size_t)frame->cols * (size_t)frame->rows;
  if (cell_count > session->surface_capacity) {
    return GEMOS_ERR_INVAL;
  }

  memcpy(session->surface_cells, cells,
         cell_count * sizeof(gemos_console_cell_t));
  session->surface_cols = frame->cols;
  session->surface_rows = frame->rows;
  session->surface_cursor_row = frame->cursor_row;
  session->surface_cursor_col = frame->cursor_col;
  session->surface_cursor_visible = frame->cursor_visible != 0U;
  session->render_mode = CONSOLE_RENDER_SURFACE;
  session->dirty = 1;
  console_damage(session);

  return (int)cell_count;
}

void console_destroy_for_pid(uint32_t owner_pid) {
  console_session_t *session;

  while ((session = console_find_by_pid(owner_pid)) != NULL) {
    if (session->window != NULL) {
      session->close_reason = CONSOLE_CLOSE_REAP;
      wm_remove_window(session->window);
      continue;
    }

    console_release_session(session);
  }
}
