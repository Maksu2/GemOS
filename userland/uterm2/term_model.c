#include "term_model.h"

#include "term_util.h"

#include <gemos/utf8.h>
#include <stddef.h>

static uint16_t term_model_line_slot(const term_model_t *model,
                                     uint16_t logical_index) {
  return (uint16_t)((model->line_head + logical_index) % UTERM2_SCROLLBACK_LINES);
}

static void term_model_mark_dirty(term_model_t *model) {
  if (model != 0) {
    model->dirty = 1;
  }
}

static void term_model_store_line(term_model_t *model, uint8_t style,
                                  const char *text, size_t length) {
  uint16_t logical_index;
  uint16_t slot;
  size_t copy_length = length;

  if (model == 0 || text == 0) {
    return;
  }

  if (copy_length > UTERM2_LINE_MAX) {
    copy_length = gemos_utf8_prefix(text, length, UTERM2_LINE_MAX);
  }

  if (model->line_count < UTERM2_SCROLLBACK_LINES) {
    logical_index = model->line_count;
    model->line_count++;
  } else {
    model->line_head = (uint16_t)((model->line_head + 1U) % UTERM2_SCROLLBACK_LINES);
    logical_index = (uint16_t)(UTERM2_SCROLLBACK_LINES - 1U);
  }

  slot = term_model_line_slot(model, logical_index);
  term_copy_n(model->lines[slot].text, sizeof(model->lines[slot].text), text,
              copy_length);
  model->lines[slot].length = (uint16_t)term_strlen(model->lines[slot].text);
  model->lines[slot].style = style;
}

static void term_model_history_reset_browse(term_model_t *model) {
  if (model == 0) {
    return;
  }

  model->history_index = -1;
  model->history_draft[0] = '\0';
  model->history_draft_length = 0;
}

void term_model_init(term_model_t *model) {
  size_t row;

  if (model == 0) {
    return;
  }

  for (row = 0; row < UTERM2_SCROLLBACK_LINES; ++row) {
    model->lines[row].length = 0;
    model->lines[row].style = UTERM2_TEXT_STYLE;
    model->lines[row].text[0] = '\0';
  }

  for (row = 0; row < UTERM2_HISTORY_MAX; ++row) {
    model->history[row][0] = '\0';
  }

  model->line_head = 0;
  model->line_count = 0;
  model->input[0] = '\0';
  model->input_length = 0;
  model->cursor = 0;
  model->cols = UTERM2_START_COLS;
  model->rows = UTERM2_START_ROWS;
  model->dirty = 1;
  model->should_exit = 0;
  model->history_count = 0;
  model->history_index = -1;
  model->history_draft[0] = '\0';
  model->history_draft_length = 0;
}

void term_model_resize(term_model_t *model, uint32_t cols, uint32_t rows) {
  if (model == 0 || cols == 0U || rows == 0U ||
      cols > GEMOS_CONSOLE_MAX_COLS || rows > GEMOS_CONSOLE_MAX_ROWS) {
    return;
  }
  model->cols = cols;
  model->rows = rows;
  term_model_mark_dirty(model);
}

void term_model_mark_clean(term_model_t *model) {
  if (model != 0) {
    model->dirty = 0;
  }
}

void term_model_append_text(term_model_t *model, uint8_t style,
                            const char *text) {
  size_t start = 0;
  size_t length;

  if (model == 0 || text == 0) {
    return;
  }

  length = term_strlen(text);
  if (length == 0) {
    term_model_store_line(model, style, "", 0);
    term_model_mark_dirty(model);
    return;
  }

  while (start < length) {
    size_t chunk = 0;

    while (start + chunk < length && text[start + chunk] != '\n' &&
           chunk < UTERM2_LINE_MAX) {
      uint32_t cp;
      size_t n = gemos_utf8_next(text + start + chunk, length - start - chunk, &cp);
      if (n > UTERM2_LINE_MAX - chunk) break;
      chunk += n;
    }

    term_model_store_line(model, style, text + start, chunk);
    start += chunk;

    if (start < length && text[start] == '\n') {
      start++;
      if (chunk == 0) {
        term_model_store_line(model, style, "", 0);
      }
    }
  }

  term_model_mark_dirty(model);
}

void term_model_append_command(term_model_t *model, const char *command) {
  char line[UTERM2_LINE_MAX + 1U];

  if (model == 0 || command == 0) {
    return;
  }

  line[0] = '\0';
  term_copy(line, sizeof(line), UTERM2_PROMPT);
  term_copy(line + term_strlen(line), sizeof(line) - term_strlen(line), command);
  term_model_append_text(model, UTERM2_PROMPT_STYLE, line);
}

void term_model_clear_transcript(term_model_t *model) {
  if (model == 0) {
    return;
  }

  model->line_head = 0;
  model->line_count = 0;
  term_model_mark_dirty(model);
}

int term_model_push_input_char(term_model_t *model, uint32_t cp) {
  char bytes[4];
  size_t n = gemos_utf8_encode(cp, bytes);
  if (!model || !gemos_utf8_printable(cp) || !n ||
      model->input_length + n >= UTERM2_INPUT_MAX) return 0;
  for (size_t i = model->input_length; i > model->cursor; --i)
    model->input[i - 1 + n] = model->input[i - 1];
  for (size_t i = 0; i < n; ++i) model->input[model->cursor + i] = bytes[i];
  model->cursor += n;
  model->input_length += n;
  model->input[model->input_length] = '\0';
  term_model_mark_dirty(model);
  return 1;
}

static void term_model_remove(term_model_t *model, size_t from, size_t to) {
  for (size_t i = to; i <= model->input_length; ++i)
    model->input[from + i - to] = model->input[i];
  model->input_length -= to - from;
  model->cursor = from;
  term_model_mark_dirty(model);
}

int term_model_backspace(term_model_t *model) {
  if (!model || !model->cursor) return 0;
  term_model_remove(model, gemos_utf8_prev(model->input, model->cursor), model->cursor);
  return 1;
}

void term_model_delete(term_model_t *model) {
  if (model->cursor < model->input_length) {
    uint32_t cp;
    size_t n = gemos_utf8_next(model->input + model->cursor,
                               model->input_length - model->cursor, &cp);
    term_model_remove(model, model->cursor, model->cursor + n);
  }
}

void term_model_move(term_model_t *model, uint32_t key) {
  uint32_t cp;
  if (key == GEMOS_KEY_LEFT) model->cursor = gemos_utf8_prev(model->input, model->cursor);
  if (key == GEMOS_KEY_RIGHT)
    model->cursor += gemos_utf8_next(model->input + model->cursor,
                                    model->input_length - model->cursor, &cp);
  if (key == GEMOS_KEY_HOME) model->cursor = 0;
  if (key == GEMOS_KEY_END) model->cursor = model->input_length;
  term_model_mark_dirty(model);
}

void term_model_take_input(term_model_t *model, char *buffer, size_t capacity) {
  if (model == 0 || buffer == 0 || capacity == 0U) {
    return;
  }

  term_copy(buffer, capacity, model->input);
  model->input_length = 0;
  model->cursor = 0;
  model->input[0] = '\0';
  term_model_history_reset_browse(model);
  term_model_mark_dirty(model);
}

void term_model_history_commit(term_model_t *model, const char *command) {
  uint16_t index;

  if (model == 0 || command == 0 || command[0] == '\0') {
    return;
  }

  if (model->history_count > 0U &&
      term_streq(model->history[model->history_count - 1U], command)) {
    term_model_history_reset_browse(model);
    return;
  }

  if (model->history_count < UTERM2_HISTORY_MAX) {
    index = model->history_count++;
  } else {
    uint16_t i;

    for (i = 1U; i < UTERM2_HISTORY_MAX; ++i) {
      term_copy(model->history[i - 1U], sizeof(model->history[0]),
                model->history[i]);
    }
    index = (uint16_t)(UTERM2_HISTORY_MAX - 1U);
  }

  term_copy(model->history[index], sizeof(model->history[index]), command);
  term_model_history_reset_browse(model);
}

int term_model_history_prev(term_model_t *model) {
  if (model == 0 || model->history_count == 0U) {
    return 0;
  }

  if (model->history_index < 0) {
    term_copy(model->history_draft, sizeof(model->history_draft), model->input);
    model->history_draft_length = model->input_length;
    model->history_index = (int16_t)(model->history_count - 1U);
  } else if (model->history_index > 0) {
    model->history_index--;
  }

  term_copy(model->input, sizeof(model->input),
            model->history[(uint16_t)model->history_index]);
  model->input_length = (uint16_t)term_strlen(model->input);
  model->cursor = model->input_length;
  term_model_mark_dirty(model);
  return 1;
}

int term_model_history_next(term_model_t *model) {
  if (model == 0 || model->history_index < 0) {
    return 0;
  }

  if ((uint16_t)(model->history_index + 1) < model->history_count) {
    model->history_index++;
    term_copy(model->input, sizeof(model->input),
              model->history[(uint16_t)model->history_index]);
  } else {
    model->history_index = -1;
    term_copy(model->input, sizeof(model->input), model->history_draft);
  }

  model->input_length = (uint16_t)term_strlen(model->input);
  model->cursor = model->input_length;
  term_model_mark_dirty(model);
  return 1;
}
