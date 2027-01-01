#include "../common/text_surface.h"
#include "term_render.h"

#include "../common/format.h"

#include <stdint.h>

/* The rows a line takes in a view this wide: long lines wrap */
static uint32_t term_render_line_rows(const term_line_t *line, uint32_t width) {
  size_t cells = gemos_utf8_count(line->text, line->length);
  return cells ? (cells + width - 1U) / width : 1U;
}

/* The newest lines, as many as fit above the one being typed; the oldest
 * one shown may show only its end. Returns the rows taken. */
static uint32_t term_render_transcript(const term_model_t *model,
                                   gemos_console_cell_t *cells) {
  uint32_t visible_rows = model->rows - 1U;
  uint32_t width = model->cols - 2U * UTERM2_CONTENT_COL;
  uint32_t first = model->line_count;
  uint32_t taken = 0;
  uint32_t skip;
  uint32_t row = 0;

  while (first > 0U && taken < visible_rows) {
    first--;
    taken += term_render_line_rows(
        &model->lines[(model->line_head + first) % UTERM2_SCROLLBACK_LINES],
        width);
  }
  skip = taken > visible_rows ? taken - visible_rows : 0U;

  for (uint32_t index = first; index < model->line_count; ++index) {
    const term_line_t *line =
        &model->lines[(model->line_head + index) % UTERM2_SCROLLBACK_LINES];
    uint32_t parts = term_render_line_rows(line, width);

    const char *text = line->text;
    for (uint32_t part = 0; part < parts; ++part) {
      if (skip) {
        --skip;
      } else {
        gemos_text_surface_write_text_n(cells, model->cols, model->rows,
            row++, UTERM2_CONTENT_COL, line->style, text, width);
      }
      for (uint32_t i = 0; i < width && *text; ++i) (void)gemos_utf8_znext(&text);
    }
  }
  return row;
}

static uint32_t term_render_prompt(const term_model_t *model, uint32_t prompt_row,
                                   gemos_console_cell_t *cells) {
  uint32_t prompt_length = (uint32_t)gemos_strlen(UTERM2_PROMPT);
  uint32_t available = model->cols - UTERM2_CONTENT_COL - prompt_length - 1U;
  const char *start = model->input;
  uint32_t cursor = gemos_utf8_count(model->input, model->cursor);

  gemos_text_surface_write_text(cells, model->cols, model->rows, prompt_row,
                                UTERM2_CONTENT_COL, UTERM2_PROMPT_STYLE,
                                UTERM2_PROMPT);

  while (cursor > available) {
    (void)gemos_utf8_znext(&start);
    --cursor;
  }
  gemos_text_surface_write_text_n(cells, model->cols, model->rows, prompt_row,
      UTERM2_CONTENT_COL + prompt_length, UTERM2_TEXT_STYLE, start, available);
  return UTERM2_CONTENT_COL + prompt_length + cursor;
}

void term_render_build_frame(term_model_t *model, int32_t pid,
                             gemos_console_frame_t *frame,
                             gemos_console_cell_t *cells) {
  uint32_t cursor_col;

  if (model == 0 || frame == 0 || cells == 0) {
    return;
  }

  gemos_text_surface_clear(cells, model->cols, model->rows, UTERM2_TEXT_STYLE);
  (void)pid;
  uint32_t prompt_row = term_render_transcript(model, cells);
  cursor_col = term_render_prompt(model, prompt_row, cells);

  frame->cols = model->cols;
  frame->rows = model->rows;
  frame->cursor_row = prompt_row;
  frame->cursor_col = cursor_col;
  frame->cursor_visible = 1U;
  frame->cells = cells;
}
