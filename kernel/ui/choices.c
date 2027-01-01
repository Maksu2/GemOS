#include "choices.h"
#include "palette.h"
#include "words.h"
#include "../../drivers/serial.h"
#include "../console.h"
#include "../fs/disk_work.h"
#include "../fs/gemfs.h"
#include "../include/gui_loop.h"
#include <string.h>

#define PATH "/System.cfg"

static int sink(void *ctx, uint32_t offset, const void *data, uint32_t len) {
  memcpy((char *)ctx + offset, data, len);
  return 0;
}

static char value_of(const char *text, const char *key) {
  size_t n = strlen(key);
  for (; *text; ++text) {
    if (!strncmp(text, key, n)) return text[n];
    text = strchr(text, '\n');
    if (!text) break;
  }
  return '\0';
}

void ui_choices_load(void) {
  char text[129] = "";
  bool dark = false;
  unsigned stone = 0;
  if (gemfs_available() && gemfs_read_file(PATH, sizeof(text) - 1, sink, text) > 0) {
    char c = value_of(text, "stone=");
    if (c >= '0' && c < '0' + UI_STONES) stone = (unsigned)(c - '0');
    dark = value_of(text, "dark=") == '1';
    ui_words_set(value_of(text, "lang=") != 'e');
  }
  ui_palette_set(stone, dark);
}

static void save(const void *data) {
  const char *text = data;
  int length = (int)strlen(text);
  if (gemfs_write(PATH, text, (uint32_t)length, GEMFS_FLAG_SYSTEM, 0) == length)
    serial_print("[SETTINGS] Saved\n");
  else
    serial_print("[SETTINGS] Not saved\n");
}

static void changed(void) {
  char text[] = "stone=0\ndark=0\nlang=en\n";
  text[6] = (char)('0' + ui_stone());
  text[13] = ui_dark() ? '1' : '0';
  if (ui_words_polish()) memcpy(text + 20, "pl", 2);
  kernel_request_redraw();
  console_colors_changed();
  if (gemfs_available()) (void)disk_work_submit(save, text, sizeof(text));
}

void ui_choose_stone(unsigned stone) { ui_palette_set(stone, ui_dark()); changed(); }
void ui_choose_dark(bool dark) { ui_palette_set(ui_stone(), dark); changed(); }
void ui_choose_polish(bool polish) { ui_words_set(polish); changed(); }
