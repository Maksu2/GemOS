#include "../common/hosted_app.h"
#include "textedit_render.h"
#include "textedit_state.h"
#include "textedit_theme.h"
#include <gemos/window_abi.h>

static gemos_hosted_app_t textedit_app;
static utextedit_state_t textedit_state;
static gemos_console_cell_t textedit_cells[GEMOS_CONSOLE_MAX_CELLS];

/* argv[1], when given, is the file to open (the File Explorer passes it). */
int main(int argc, char **argv) {
  int32_t poll_result;

  /* the mouse places the cursor and selects; the window can be resized */
  if (gemos_hosted_app_open(&textedit_app, UTEXTEDIT_TITLE,
                            UTEXTEDIT_START_COLS, UTEXTEDIT_START_ROWS,
                            GEMOS_CONSOLE_FLAG_POINTER |
                                GEMOS_CONSOLE_FLAG_RESIZABLE |
                                GEMOS_CONSOLE_FLAG_UNICODE) < 0) {
    static const char open_failed[] = "UTEXTEDIT failed to open console\n";
    gemos_debug_write(open_failed, sizeof(open_failed) - 1U);
    return 1;
  }

  static const gemos_window_menu_t commands = {
      .count = 6, .items = {{'n', "New"}, {'o', "Open"}, {'s', "Save"},
                           {'a', "Save as"}, {'f', "Find"}, {'q', "Close"}},
  };
  (void)gemos_syscall2(SYS_window_actions, textedit_app.console_handle, (uintptr_t)&commands);
  utextedit_state_init(&textedit_state);
  if (argc > 1) {
    utextedit_state_open_start_file(&textedit_state, argv[1]);
  }

  for (;;) {
    if (textedit_state.dirty) {
      utextedit_render_build_frame(&textedit_state, &textedit_app.frame,
                                   textedit_cells);
      if (gemos_hosted_app_present(&textedit_app, textedit_cells) < 0) {
        return 3;
      }
      utextedit_state_mark_clean(&textedit_state);
    }

    if (textedit_state.should_exit) {
      return 0;
    }

    /* Sleep until the next event, then handle everything queued. */
    poll_result =
        gemos_hosted_app_wait_event(&textedit_app, GEMOS_WAIT_FOREVER);
    while (poll_result == 1) {
      if (textedit_app.event.type == GEMOS_WINDOW_MENU_ACTION) {
        uint32_t action = textedit_app.event.key_code;
        textedit_app.event = (gemos_console_event_t){
            GEMOS_CONSOLE_EVENT_KEY, 0, action == 'a' ? 's' : action,
            GEMOS_KEYMOD_CTRL | (action == 'a' ? GEMOS_KEYMOD_SHIFT : 0)};
      }
      utextedit_state_handle_event(&textedit_state, &textedit_app.event);
      poll_result = gemos_hosted_app_poll_event(&textedit_app);
    }

    if (poll_result < 0) {
      return 2;
    }
  }
}
