#include "system_ui.h"
#include "../../kernel/app/app_manager.h"
#include "../../kernel/gfx/icons.h"
#include "../../kernel/gui/wallpaper.h"
#include "../../kernel/fs/disk_work.h"
#include "../../kernel/gui/wm/wm.h"
#include "../../kernel/include/heap.h"
#include "../../kernel/ui/theme.h"
#include <gemos/syscall_abi.h>

static app_t settings;
static window_t *window;
static const char *status;
static bool clearing;

static void clear_wallpaper(const void *unused) {
  (void)unused;
  int result = wallpaper_clear();
  status = result == GEMOS_OK ? "Default wallpaper restored." :
           result == GEMOS_ERR_BUSY ? "A wallpaper change is in progress. Try again." :
                                      "Could not save the default wallpaper on GemFS.";
  clearing = false;
  wm_damage_app_clients(&settings);
}

static void render(window_t *w) {
  system_fill(w, 0, 0, w->client_rect.w, w->client_rect.h, UI_PAPER);
  system_text(w, 20, 22, "Open a picture from GemFS in Photos and click Set wallpaper.", UI_INK);
  system_text(w, 20, 48, "Keep the file at the same path for the next start.", UI_MUTED);
  system_button(w, 20, 87, 116, "Open Photos");
  system_button(w, 147, 87, 123, "Use default");
  system_text(w, 20, 139, status, UI_MUTED);
}

static void handle(window_t *w, event_t *event) {
  int x, y;
  if (!system_click(w, event, &x, &y) || y < 87 || y >= 117) {
    return;
  }
  if (x >= 20 && x < 136) {
    app_open("Photos");
  } else if (x >= 147 && x < 270 && !clearing) {
    clearing = disk_work_submit(clear_wallpaper, NULL, 0);
    status = clearing ? "Saving the default wallpaper..." : "Disk queue is busy. Try again.";
    wm_damage_app_clients(&settings);
  }
}

static void open(void) {
  if (!window && !clearing) {
    status = "";
  }
  system_open(&settings, &window, 520, 200);
}

static void close(window_t *w) { window = NULL; kfree(w); }

static app_t settings = {.name = "Wallpaper", .icon = &icon_system, .open = open,
                         .render = render, .handle_event = handle, .close = close};

void wallpaper_settings_register(void) { app_register(&settings); }
