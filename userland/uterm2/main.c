#include "../common/hosted_app.h"
#include "term_commands.h"
#include "term_input.h"
#include "term_model.h"
#include "term_render.h"
#include "term_theme.h"

#include <gemos/window_abi.h>
#include <stddef.h>
#include <stdint.h>

enum { SHELL_HELP = 1, SHELL_CLEAR, SHELL_CLOSE };

static gemos_hosted_app_t app_host;
static term_model_t app_model;
static char app_command[UTERM2_INPUT_MAX];
static gemos_console_cell_t app_frame_cells[GEMOS_CONSOLE_MAX_CELLS];

int main(void) {
  int32_t poll_result;

  if (gemos_hosted_app_open(&app_host, UTERM2_TITLE, UTERM2_START_COLS,
                            UTERM2_START_ROWS,
                            GEMOS_CONSOLE_FLAG_RESIZABLE |
                                GEMOS_CONSOLE_FLAG_UNICODE) < 0) {
    static const char open_failed[] = "UTERM2 failed to open console\n";
    gemos_debug_write(open_failed, sizeof(open_failed) - 1U);
    return 1;
  }

  static const gemos_window_menu_t commands = {
      .count = 3, .items = {{SHELL_HELP, "\1Help"}, {SHELL_CLEAR, "\1Clear"}, {SHELL_CLOSE, "\1Close"}},
  };
  (void)gemos_syscall2(SYS_window_actions, app_host.console_handle, (uintptr_t)&commands);
  term_model_init(&app_model);
  term_model_append_text(&app_model, UTERM2_HINT_STYLE,
                         "Type 'help' to list commands.");

  for (;;) {
    if (app_model.dirty) {
      term_render_build_frame(&app_model, app_host.pid, &app_host.frame,
                              app_frame_cells);
      if (gemos_hosted_app_present(&app_host, app_frame_cells) < 0) {
        return 3;
      }
      term_model_mark_clean(&app_model);
    }

    if (app_model.should_exit) {
      return 0;
    }

    /* Sleep until the next event, then handle everything queued. */
    poll_result = gemos_hosted_app_wait_event(&app_host, GEMOS_WAIT_FOREVER);
    while (poll_result == 1) {
      if (app_host.event.type == GEMOS_WINDOW_MENU_ACTION) {
        switch (app_host.event.key_code) {
        case SHELL_HELP: term_commands_execute(&app_model, "help"); break;
        case SHELL_CLEAR: term_commands_execute(&app_model, "clear"); break;
        case SHELL_CLOSE: term_commands_execute(&app_model, "exit"); break;
        }
      } else if (term_input_handle_event(&app_model, &app_host.event, app_command,
                                  sizeof(app_command)) ==
          TERM_INPUT_SUBMIT) {
        term_model_append_command(&app_model, app_command);
        term_commands_execute(&app_model, app_command);
      }
      poll_result = gemos_hosted_app_poll_event(&app_host);
    }

    if (poll_result < 0) {
      return 2;
    }
  }
}
