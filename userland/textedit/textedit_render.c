#include "textedit_render.h"

#include "../common/format.h"
#include "../common/text_surface.h"
#include "textedit_theme.h"

/* Where the question box goes in the current grid */
typedef struct {
  uint32_t row;
  uint32_t col;
  uint32_t width;
  uint32_t text_max; /* typed text, one cell kept for the cursor */
} utextedit_dialog_t;

static utextedit_dialog_t utextedit_render_dialog_box(
    const utextedit_state_t *state) {
  utextedit_dialog_t box;
  uint32_t below = (utextedit_body_rows(state) - UTEXTEDIT_DIALOG_ROWS) / 2U;

  box.width = state->cols - 12U < UTEXTEDIT_DIALOG_WIDTH_MAX
                  ? state->cols - 12U
                  : UTEXTEDIT_DIALOG_WIDTH_MAX;
  box.col = (state->cols - box.width) / 2U;
  box.row = UTEXTEDIT_BODY_TOP_ROW + (below < 6U ? below : 6U);
  box.text_max = box.width - 5U;
  return box;
}

static void utextedit_render_put(const utextedit_state_t *state,
                                 gemos_console_cell_t *cells, uint32_t row,
                                 uint32_t col, uint8_t style, uint32_t ch) {
  if (cells == 0 || row >= state->rows || col >= state->cols) {
    return;
  }

  gemos_console_put_cell(&cells[row * state->cols + col], ch, style);
}

/* The end of text in at most max characters, "..." in front if cut */
static void utextedit_render_tail(char *out, size_t capacity,
                                  const char *text, size_t max) {
  size_t length = gemos_strlen(text);
  size_t count = gemos_utf8_count(text, length);
  size_t prefix = 0;
  if (count > max && max >= 4U) {
    size_t skip = count - (max - 3U);
    while (skip--) (void)gemos_utf8_znext(&text);
    gemos_copy(out, capacity, "...");
    prefix = 3;
    length = gemos_strlen(text);
  }
  length = gemos_utf8_prefix(text, length, capacity - prefix - 1U);
  gemos_copy_n(out + prefix, capacity - prefix, text, length);
}

static void utextedit_render_header(const utextedit_state_t *state,
                                    gemos_console_cell_t *cells) {
  char title_right[4U * UTEXTEDIT_HEADER_NAME_MAX + 3U];
  uint32_t room = state->cols - 2U * UTEXTEDIT_CONTENT_COL;
  uint32_t title_length = (uint32_t)gemos_strlen(UTEXTEDIT_TITLE);
  /* the name with " *" next to the title, two spaces between them */
  uint32_t name_max = room > title_length + 12U ? room - title_length - 4U
                                                : 8U;
  size_t length;

  if (name_max > UTEXTEDIT_HEADER_NAME_MAX) {
    name_max = UTEXTEDIT_HEADER_NAME_MAX;
  }
  gemos_text_surface_fill_row(cells, state->cols, state->rows,
                              UTEXTEDIT_HEADER_ROW, UTEXTEDIT_STATUS_STYLE,
                              ' ');
  utextedit_render_tail(title_right, sizeof(title_right),
                        state->path[0] != '\0' ? state->path : "Untitled",
                        name_max);
  if (utextedit_document_modified(&state->document)) {
    length = gemos_strlen(title_right);
    if (length + 2U < sizeof(title_right)) {
      title_right[length++] = ' ';
      title_right[length++] = '*';
      title_right[length] = '\0';
    }
  }

  gemos_text_surface_write_ends(cells, state->cols, state->rows,
                                UTEXTEDIT_HEADER_ROW, UTEXTEDIT_CONTENT_COL,
                                UTEXTEDIT_STATUS_STYLE, UTEXTEDIT_TITLE,
                                UTEXTEDIT_STATUS_STYLE, title_right);
  gemos_text_surface_write_hline(cells, state->cols, state->rows, 1U,
                                 UTEXTEDIT_CONTENT_COL, room,
                                 UTEXTEDIT_DIM_STYLE, '-');
}

static void utextedit_render_body(const utextedit_state_t *state,
                                  gemos_console_cell_t *cells) {
  uint32_t body_cols = utextedit_body_cols(state);
  uint32_t body_rows = utextedit_body_rows(state);
  uint32_t visual_row = 0U;
  uint32_t visual_col = 0U;
  uint32_t offset;
  uint32_t selection_start;
  uint32_t selection_end;
  int selected;

  if (state->document.length == 0U) {
    gemos_text_surface_write_text(
        cells, state->cols, state->rows, UTEXTEDIT_BODY_TOP_ROW,
        UTEXTEDIT_CONTENT_COL, UTEXTEDIT_DIM_STYLE,
        "Untitled document. Start typing.");
    return;
  }

  selected = utextedit_document_selection(&state->document, &selection_start,
                                          &selection_end);
  for (offset = 0U; offset < state->document.length;) {
    uint32_t ch;
    size_t n = gemos_utf8_next(state->document.text + offset, state->document.length - offset, &ch);
    uint8_t style = selected && offset >= selection_start &&
                            offset < selection_end
                        ? UTEXTEDIT_SELECTED_STYLE
                        : UTEXTEDIT_TEXT_STYLE;

    if (visual_row > state->viewport_top_row + body_rows) {
      break; /* below the view */
    }
    /* a selected line end shows as one selected cell */
    if ((ch != '\n' || style == UTEXTEDIT_SELECTED_STYLE) &&
        visual_row >= state->viewport_top_row &&
        visual_row < state->viewport_top_row + body_rows) {
      utextedit_render_put(
          state, cells,
          UTEXTEDIT_BODY_TOP_ROW + (visual_row - state->viewport_top_row),
          UTEXTEDIT_CONTENT_COL + visual_col, style, ch == '\n' ? ' ' : ch);
    }

    offset += n;
    if (ch == '\n') {
      visual_row++;
      visual_col = 0U;
    } else {
      visual_col++;
      if (visual_col >= body_cols) {
        visual_row++;
        visual_col = 0U;
      }
    }
  }
}

static void utextedit_render_status(const utextedit_state_t *state,
                                    gemos_console_cell_t *cells) {
  char left[64];
  char selected_text[16];
  uint32_t selection_start;
  uint32_t selection_end;
  char row_text[16];
  char col_text[16];
  char bytes_text[16];
  uint32_t cursor_row;
  uint32_t cursor_col;
  uint32_t status_row = state->rows - 2U;
  size_t offset = 0U;

  utextedit_document_cursor_visual_position(&state->document,
                                            utextedit_body_cols(state),
                                            &cursor_row, &cursor_col);
  gemos_u32_to_text(cursor_row + 1U, row_text, sizeof(row_text));
  gemos_u32_to_text(cursor_col + 1U, col_text, sizeof(col_text));
  gemos_u32_to_text(state->document.length, bytes_text, sizeof(bytes_text));

  gemos_copy(left, sizeof(left), "Ln ");
  offset = gemos_strlen(left);
  gemos_copy(left + offset, sizeof(left) - offset, row_text);
  offset = gemos_strlen(left);
  gemos_copy(left + offset, sizeof(left) - offset, "  Col ");
  offset = gemos_strlen(left);
  gemos_copy(left + offset, sizeof(left) - offset, col_text);
  offset = gemos_strlen(left);
  gemos_copy(left + offset, sizeof(left) - offset, "  Bytes ");
  offset = gemos_strlen(left);
  gemos_copy(left + offset, sizeof(left) - offset, bytes_text);
  if (utextedit_document_selection(&state->document, &selection_start,
                                   &selection_end)) {
    gemos_u32_to_text(gemos_utf8_count(state->document.text + selection_start,
                                       selection_end - selection_start), selected_text,
                      sizeof(selected_text));
    offset = gemos_strlen(left);
    gemos_copy(left + offset, sizeof(left) - offset, "  Selected ");
    offset = gemos_strlen(left);
    gemos_copy(left + offset, sizeof(left) - offset, selected_text);
  }

  /* in a narrow window the message wins over the position */
  gemos_text_surface_fill_row(cells, state->cols, state->rows, status_row,
                              UTEXTEDIT_DIM_STYLE, ' ');
  gemos_text_surface_write_ends(
      cells, state->cols, state->rows, status_row, UTEXTEDIT_CONTENT_COL,
      UTEXTEDIT_DIM_STYLE, left,
      state->status_error ? UTEXTEDIT_ERROR_STYLE : UTEXTEDIT_DIM_STYLE,
      state->status);
}

/* One line of the dialog box: "| text |". The console draws every
 * character in its own cell, so the right bar lines up. */
static void utextedit_render_dialog_line(const utextedit_state_t *state,
                                         const utextedit_dialog_t *box,
                                         gemos_console_cell_t *cells,
                                         uint32_t row, uint8_t style,
                                         const char *text) {
  gemos_text_surface_write_hline(cells, state->cols, state->rows, row, box->col,
                                 box->width, UTEXTEDIT_TEXT_STYLE, ' ');
  utextedit_render_put(state, cells, row, box->col, UTEXTEDIT_ACCENT_STYLE,
                       '|');
  utextedit_render_put(state, cells, row, box->col + box->width - 1U,
                       UTEXTEDIT_ACCENT_STYLE, '|');
  gemos_text_surface_write_text_n(cells, state->cols, state->rows, row,
                                  box->col + 2U, style, text,
                                  box->width - 4U);
}

/* A box over the text while the editor asks something. */
static void utextedit_render_dialog(const utextedit_state_t *state,
                                    gemos_console_cell_t *cells) {
  utextedit_dialog_t box = utextedit_render_dialog_box(state);
  char line[UTEXTEDIT_DIALOG_TEXT_LIMIT + 1U];
  char name[4U * UTEXTEDIT_DIALOG_TEXT_LIMIT + 1U];
  const char *title;
  const char *keys;
  size_t length;
  uint32_t row = box.row;

  if (state->prompt == UTEXTEDIT_PROMPT_NONE) {
    return;
  }
  if (state->prompt == UTEXTEDIT_PROMPT_UNSAVED) {
    utextedit_render_tail(name, sizeof(name),
                          state->path[0] != '\0' ? state->path : "Untitled",
                          box.text_max >= 34U ? box.text_max - 30U : 4U);
    gemos_copy(line, sizeof(line), "Save the changes to ");
    length = gemos_strlen(line);
    gemos_copy(line + length, sizeof(line) - length, name);
    length = gemos_strlen(line);
    gemos_copy(line + length, sizeof(line) - length, "?");
    title = line;
    keys = "Y  save      N  discard      Esc  cancel";
  } else if (state->prompt == UTEXTEDIT_PROMPT_FIND) {
    title = "Find (any case):";
    keys = "Enter  find next      Esc  cancel      Ctrl+G  find again";
    utextedit_render_tail(name, sizeof(name), state->input, box.text_max);
  } else {
    title = state->prompt == UTEXTEDIT_PROMPT_OPEN ? "Open file:" : "Save as:";
    keys = state->prompt == UTEXTEDIT_PROMPT_OPEN
               ? "Enter  open      Esc  cancel"
               : "Enter  save      Esc  cancel";
    utextedit_render_tail(name, sizeof(name), state->input, box.text_max);
  }

  gemos_text_surface_write_hline(cells, state->cols, state->rows, row, box.col,
                                 box.width, UTEXTEDIT_ACCENT_STYLE, '-');
  utextedit_render_dialog_line(state, &box, cells, ++row,
                               UTEXTEDIT_ACCENT_STYLE, title);
  utextedit_render_dialog_line(
      state, &box, cells, ++row, UTEXTEDIT_TEXT_STYLE,
      state->prompt == UTEXTEDIT_PROMPT_UNSAVED ? "" : name);
  utextedit_render_dialog_line(state, &box, cells, ++row, UTEXTEDIT_DIM_STYLE,
                               keys);
  gemos_text_surface_write_hline(cells, state->cols, state->rows, ++row,
                                 box.col, box.width, UTEXTEDIT_ACCENT_STYLE,
                                 '-');
}

static void utextedit_render_footer(const utextedit_state_t *state,
                                    gemos_console_cell_t *cells) {
  uint32_t footer_row = state->rows - 1U;

  gemos_text_surface_fill_row(cells, state->cols, state->rows, footer_row,
                              UTEXTEDIT_DIM_STYLE, ' ');
  gemos_text_surface_write_ends(
      cells, state->cols, state->rows, footer_row, UTEXTEDIT_CONTENT_COL,
      UTEXTEDIT_DIM_STYLE,
      "Ctrl+S Save  Ctrl+O Open  Ctrl+F Find  Ctrl+Z Undo  Ctrl+Y Redo",
      UTEXTEDIT_DIM_STYLE, "Esc close");
}

void utextedit_render_build_frame(const utextedit_state_t *state,
                                  gemos_console_frame_t *frame,
                                  gemos_console_cell_t *cells) {
  utextedit_dialog_t box;
  uint32_t cursor_row;
  uint32_t cursor_col;

  if (state == 0 || frame == 0 || cells == 0) {
    return;
  }

  gemos_text_surface_clear(cells, state->cols, state->rows,
                           UTEXTEDIT_TEXT_STYLE);
  utextedit_render_header(state, cells);
  utextedit_render_body(state, cells);
  utextedit_render_status(state, cells);
  utextedit_render_footer(state, cells);
  utextedit_render_dialog(state, cells);
  utextedit_document_cursor_visual_position(&state->document,
                                            utextedit_body_cols(state),
                                            &cursor_row, &cursor_col);

  frame->cols = state->cols;
  frame->rows = state->rows;
  frame->cursor_row = UTEXTEDIT_BODY_TOP_ROW;
  frame->cursor_col = UTEXTEDIT_CONTENT_COL;
  frame->cursor_visible = 1U;
  if (cursor_row >= state->viewport_top_row &&
      cursor_row < state->viewport_top_row + utextedit_body_rows(state)) {
    frame->cursor_row =
        UTEXTEDIT_BODY_TOP_ROW + (cursor_row - state->viewport_top_row);
    frame->cursor_col = UTEXTEDIT_CONTENT_COL + cursor_col;
  }
  if (state->prompt == UTEXTEDIT_PROMPT_UNSAVED) {
    frame->cursor_visible = 0U;
  } else if (state->prompt != UTEXTEDIT_PROMPT_NONE) {
    box = utextedit_render_dialog_box(state);
    frame->cursor_row = box.row + 2U;
    size_t count = gemos_utf8_count(state->input, state->input_length);
    frame->cursor_col = box.col + 2U + (count < box.text_max ? count : box.text_max);
  }
  frame->cells = cells;
}
