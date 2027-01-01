#ifndef UTERM2_TERM_THEME_H
#define UTERM2_TERM_THEME_H

#include "../common/app_theme.h"

#include <gemos/console_abi.h>

#define UTERM2_TITLE "\1Terminal"
#define UTERM2_PROMPT "> "

/* The window opens with this grid; it can be resized (term_model_t's cols
 * and rows). The line being typed stands right below the last one said. */
#define UTERM2_START_COLS 64U
#define UTERM2_START_ROWS 16U
#define UTERM2_SCROLLBACK_LINES 32U
#define UTERM2_LINE_MAX 128U /* a longer line is cut; the view wraps lines */
#define UTERM2_INPUT_MAX 96U
#define UTERM2_HISTORY_MAX 4U

#define UTERM2_CONTENT_COL 1U

#define UTERM2_STATUS_STYLE GEMOS_APP_STYLE_STATUS
#define UTERM2_TEXT_STYLE GEMOS_APP_STYLE_TEXT
#define UTERM2_HINT_STYLE GEMOS_APP_STYLE_DIM
#define UTERM2_PROMPT_STYLE GEMOS_APP_STYLE_ACCENT
#define UTERM2_ERROR_STYLE GEMOS_APP_STYLE_ERROR

#endif /* UTERM2_TERM_THEME_H */
