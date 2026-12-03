#include "system_ui.h"
#include "../../drivers/rtc.h"
#include "../../drivers/serial.h"
#include "../../kernel/app/app_manager.h"
#include "../../kernel/gfx/icons.h"
#include "../../kernel/include/heap.h"
#include "../../kernel/gui/topbar/topbar.h"
#include "../../kernel/gui/wm/wm.h"
#include "../../kernel/ui/theme.h"
#include <gemos/console_abi.h>
#include <string.h>

static window_t *window;
static app_t date_time;
static char input[20];
static unsigned edit_position;
static const char *status;
static const uint8_t positions[] = {0, 1, 2, 3, 5, 6, 8, 9, 11, 12, 14, 15, 17, 18};

static void format(const rtc_date_t *date) {
  unsigned values[] = {date->year / 100, date->year % 100, date->month, date->day,
                       date->hour, date->minute, date->second};
  memcpy(input, "0000-00-00 00:00:00", sizeof(input));
  for (unsigned i = 0; i < sizeof(positions) / 2; ++i) {
    input[positions[2 * i]] = '0' + values[i] / 10;
    input[positions[2 * i + 1]] = '0' + values[i] % 10;
  }
}

static unsigned pair(unsigned at) {
  return (input[at] - '0') * 10U + (input[at + 1] - '0');
}

static void save(void) {
  rtc_date_t date = {pair(0) * 100 + pair(2), pair(5), pair(8),
                     pair(11), pair(14), pair(17)};
  rtc_source_t result = rtc_set(&date);
  switch (result) {
  case RTC_HARDWARE:
    status = "Clock set. It may reset when AC power is removed.";
    serial_print("[RTC] Date/time written and read back\n");
    break;
  case RTC_SESSION:
    status = "Clock set for this session. RTC did not confirm the change.";
    serial_print("[RTC] Date/time set for this session\n");
    break;
  case RTC_UNSET:
    status = rtc_max_year() == 2099 ? "Invalid date or time. Years 2000 through 2099."
                                   : "Invalid date or time. Years 2000 through 2069.";
    serial_print("[RTC] Rejected invalid date/time\n");
    break;
  }
  topbar_damage();
}

static void handle(window_t *w, event_t *event) {
  int x, y;
  if (system_click(w, event, &x, &y)) {
    if (y >= 114 && y < 144 && x >= 20 && x < 120) {
      save();
    } else if (y >= 55 && y < 95 && x >= 20 && x < 20 + 20 * 19) {
      unsigned pos = (unsigned)(x - 20) / 20;
      edit_position = 0;
      while (edit_position + 1 < sizeof(positions) && positions[edit_position] < pos) {
        ++edit_position;
      }
    } else {
      return;
    }
  } else if (event->type == EVENT_KEY_PRESS) {
    char ch = event->data.key.character;
    unsigned key = (unsigned char)ch;
    if (ch >= '0' && ch <= '9') {
      input[positions[edit_position]] = ch;
      if (edit_position + 1 < sizeof(positions)) {
        ++edit_position;
      }
    } else if (key == GEMOS_KEY_ENTER) {
      save();
    } else if (key == GEMOS_KEY_LEFT || key == GEMOS_KEY_BACKSPACE) {
      if (edit_position) {
        --edit_position;
      }
    } else if (key == GEMOS_KEY_RIGHT && edit_position + 1 < sizeof(positions)) {
      ++edit_position;
    } else {
      return;
    }
  } else {
    return;
  }
  wm_damage_app_clients(&date_time);
}

static void render(window_t *w) {
  system_fill(w, 0, 0, w->client_rect.w, w->client_rect.h, UI_PAPER);
  system_text(w, 20, 17, "Type the local date and time. Use arrows to move.", UI_INK);
  system_text(w, 20, 40, "YYYY-MM-DD  HH:MM:SS", UI_MUTED);
  for (unsigned i = 0; i < sizeof(input) - 1; ++i) {
    char digit[] = {input[i], '\0'};
    if (i == positions[edit_position]) {
      system_fill(w, 20 + 20 * i, 62, 19, 28, UI_SELECTION);
    }
    system_text(w, 25 + 20 * i, 69, digit, UI_INK);
  }
  system_button(w, 20, 114, 100, "Set clock");
  system_text(w, 20, 165, status, UI_MUTED);
}

static void open(void) {
  if (!window) {
    rtc_date_t date;
    rtc_source_t source = rtc_read(&date);
    switch (source) {
    case RTC_UNSET:
      serial_print("[RTC] Date unavailable or reset\n");
      date = (rtc_date_t){2000, 1, 1, 0, 0, 0};
      status = "RTC date unavailable or reset. Enter the current date and time.";
      break;
    case RTC_SESSION:
      status = "The clock is set for this session only.";
      break;
    case RTC_HARDWARE:
      status = "If the CMOS settings are lost, enter the date and time again.";
      break;
    }
    format(&date);
    edit_position = 0;
  }
  system_open(&date_time, &window, 530, 228);
}

static void close(window_t *w) { window = NULL; kfree(w); }

static app_t date_time = {.name = "Date & Time", .icon = &icon_system, .open = open, .render = render,
                         .handle_event = handle, .close = close};

void date_time_register(void) { app_register(&date_time); }
