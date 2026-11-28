#ifndef GEMOS_USERLAND_TEXTEDIT_THEME_H
#define GEMOS_USERLAND_TEXTEDIT_THEME_H

#include "../common/app_theme.h"

#include <gemos/console_abi.h>

#define UTEXTEDIT_TITLE "Text Editor"
/* The window opens with this grid. It can be resized (utextedit_state_t's
 * cols and rows): the text wraps at its width, and the status line and the
 * shortcuts are its last two rows. */
#define UTEXTEDIT_START_COLS 84U
#define UTEXTEDIT_START_ROWS 28U

#define UTEXTEDIT_HEADER_ROW 0U
#define UTEXTEDIT_BODY_TOP_ROW 2U
#define UTEXTEDIT_CONTENT_COL GEMOS_APP_LAYOUT_MARGIN_X
#define UTEXTEDIT_HEADER_NAME_MAX 48U

/* The box over the text for questions: "| text |" between two lines of
 * '-', with one cell kept for the cursor after the typed path. It is at
 * most this wide, centred, and 6 rows below the top of the text if the
 * window is tall enough. */
#define UTEXTEDIT_DIALOG_WIDTH_MAX 72U
#define UTEXTEDIT_DIALOG_TEXT_LIMIT (UTEXTEDIT_DIALOG_WIDTH_MAX - 5U)
#define UTEXTEDIT_DIALOG_ROWS 5U

#define UTEXTEDIT_STATUS_STYLE GEMOS_APP_STYLE_STATUS
#define UTEXTEDIT_TEXT_STYLE GEMOS_APP_STYLE_TEXT
#define UTEXTEDIT_DIM_STYLE GEMOS_APP_STYLE_DIM
#define UTEXTEDIT_ACCENT_STYLE GEMOS_APP_STYLE_ACCENT
#define UTEXTEDIT_ERROR_STYLE GEMOS_APP_STYLE_ERROR
#define UTEXTEDIT_SELECTED_STYLE GEMOS_CONSOLE_STYLE_SELECTED

#endif /* GEMOS_USERLAND_TEXTEDIT_THEME_H */
