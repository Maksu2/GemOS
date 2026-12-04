#include "focus.h"
#include "../../drivers/serial.h"

void ui_on_focus_changed(focus_state_t *state) {
  if (!state)
    return;

  serial_print("[FOCUS] Dispatching event. Type: ");
  if (state->type == FOCUS_DESKTOP)
    serial_print("DESKTOP\n");
  else
    serial_print("WINDOW\n");

}
