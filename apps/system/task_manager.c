#include "system_ui.h"
#include "../../drivers/serial.h"
#include "../../kernel/app/app_manager.h"
#include "../../kernel/fs/gemfs.h"
#include "../../kernel/gfx/icons.h"
#include "../../kernel/gfx/font/font.h"
#include "../../kernel/gui/wm/wm.h"
#include "../../kernel/include/heap.h"
#include "../../kernel/memory/pmm.h"
#include "../../kernel/process.h"
#include "../../kernel/ui/theme.h"
#include <gemos/console_abi.h>
#include <string.h>

#define ROWS 11
#define ROW_START 98
#define ROW_HEIGHT 21
#define NO_SELECTION 0xffffffffU

typedef struct {
  process_info_t rows[MAX_PROCESSES];
  int count;
  uint32_t ram_used, ram_total, disk_used, disk_total;
} snapshot_t;

static app_t manager;
static window_t *window;
static snapshot_t view;
static uint32_t selected = NO_SELECTION, confirmation;
static unsigned page;
static char target_name[56];
static const char *status;

static const process_info_t *find(uint32_t pid) {
  for (int i = 0; i < view.count; ++i) {
    if (view.rows[i].pid == pid) {
      return &view.rows[i];
    }
  }
  return NULL;
}

static bool refresh(void) {
  snapshot_t next;
  memset(&next, 0, sizeof(next));
  next.count = process_list(next.rows);
  heap_stats_t heap;
  heap_get_stats(&heap);
  next.ram_total = pmm_usable_kib();
  uint32_t free = page_frames_free() * 4U + heap.free_bytes / 1024U;
  next.ram_used = free < next.ram_total ? next.ram_total - free : 0;
  if (gemfs_space(&next.disk_total, &free) && free < next.disk_total) {
    next.disk_used = next.disk_total - free;
  }
  bool changed = memcmp(&next, &view, sizeof(next)) != 0;
  view = next;
  if (page * ROWS > (unsigned)view.count) {
    page = (unsigned)view.count / ROWS;
  }
  return changed;
}

static bool changed(void) { return window && refresh(); }

static void space_line(window_t *w, int y, const char *label,
                       uint32_t used, uint32_t total) {
  char line[70];
  char *end = system_append(line, label);
  if (!total) {
    system_append(end, "Unavailable");
  } else {
    end = system_mib(end, used);
    end = system_append(end, " of ");
    end = system_mib(end, total);
    system_append(end, " MiB used");
  }
  system_text(w, 16, y, line, UI_INK);
}

static void draw_row(window_t *w, int y, uint32_t pid,
                     const char *name, const char *state, uint32_t kib) {
  if (pid == selected) {
    system_fill(w, 12, y, w->client_rect.w - 24, ROW_HEIGHT, UI_SELECTION);
  }
  char number[22];
  system_number(number, pid, 10, 1);
  system_text(w, 16, y + 2, number, UI_INK);
  font_draw_text_fit(&w->ctx, w->client_rect.x + 100, w->client_rect.y + y + 2,
                     name, 14, UI_INK, 228);
  system_text(w, 336, y + 2, state, UI_MUTED);
  if (pid) {
    system_number(number, kib, 10, 1);
    system_text(w, 450, y + 2, number, UI_INK);
  }
}

static void render(window_t *w) {
  system_fill(w, 0, 0, w->client_rect.w, w->client_rect.h, UI_PAPER);
  space_line(w, 14, "Usable RAM   ", view.ram_used, view.ram_total);
  space_line(w, 38, "GemFS          ", view.disk_used, view.disk_total);
  system_fill(w, 12, 70, w->client_rect.w - 24, 25, UI_PAPER_SHADED);
  system_text(w, 16, 75, "PID", UI_MUTED);
  system_text(w, 100, 75, "Program", UI_MUTED);
  system_text(w, 336, 75, "State", UI_MUTED);
  system_text(w, 450, 75, "User KiB", UI_MUTED);
  for (unsigned row = 0; row < ROWS; ++row) {
    unsigned index = page * ROWS + row;
    if (index > (unsigned)view.count) {
      break;
    }
    int y = ROW_START + (int)row * ROW_HEIGHT;
    if (index == 0) {
      draw_row(w, y, 0, "GemOS kernel and desktop", "Protected", 0);
    } else {
      const process_info_t *p = &view.rows[index - 1];
      const char *state = p->stop_protected ? "Protected" :
                          p->state == PROC_BLOCKED ? "Waiting" : "Runnable";
      draw_row(w, y, p->pid, p->name, state, p->user_kib);
    }
  }
  if (confirmation) {
    char line[120];
    char *end = system_append(line, "End ");
    end = system_append(end, target_name);
    end = system_append(end, " (PID ");
    end = system_number(end, confirmation, 10, 1);
    system_append(end, ")? Unsaved work may be lost.");
    system_text(w, 16, 347, line, UI_ERROR);
    system_button(w, 16, 372, 110, "Confirm end");
    system_button(w, 136, 372, 86, "Cancel");
  } else {
    system_text(w, 16, 347, status, UI_MUTED);
    system_button(w, 16, 372, 110, "End process");
    if (page) {
      system_button(w, 365, 372, 74, "Previous");
    }
    if ((page + 1) * ROWS <= (unsigned)view.count) {
      system_button(w, 449, 372, 62, "Next");
    }
  }
}

static void ask_to_stop(void) {
  const process_info_t *p = find(selected);
  if (selected == 0 || (p && p->stop_protected)) {
    status = "This process is protected.";
    serial_print("[TASKS] Protected process\n");
  } else if (p) {
    confirmation = p->pid;
    memcpy(target_name, p->name, sizeof(target_name));
    serial_print("[TASKS] Confirmation requested for PID=");
    serial_print_dec(confirmation);
    serial_print("\n");
  } else {
    status = "Select a running process first.";
  }
}

static void confirm_stop(void) {
  if (process_request_stop(confirmation)) {
    status = "Stop requested.";
    serial_print("[TASKS] Stop requested for PID=");
    serial_print_dec(confirmation);
    serial_print("\n");
  } else {
    status = "That process is no longer available.";
    serial_print("[TASKS] Confirmed process is gone\n");
  }
  confirmation = 0;
  selected = NO_SELECTION;
  refresh();
}

static void handle(window_t *w, event_t *event) {
  int x, y;
  if (event->type == EVENT_KEY_PRESS && confirmation &&
      event->data.key.character == GEMOS_KEY_ESC) {
    confirmation = 0;
  } else if (!system_click(w, event, &x, &y)) {
    return;
  } else if (y >= 372 && y < 402) {
    if (x >= 16 && x < 126) {
      if (confirmation) {
        confirm_stop();
      } else {
        ask_to_stop();
      }
    } else if (confirmation && x >= 136 && x < 222) {
      confirmation = 0;
    } else if (!confirmation && x >= 365 && x < 439 && page) {
      --page;
    } else if (!confirmation && x >= 449 && x < 511 &&
               (page + 1) * ROWS <= (unsigned)view.count) {
      ++page;
    }
  } else if (!confirmation && x >= 12 && x < w->client_rect.w - 12 &&
             y >= ROW_START && y < ROW_START + ROWS * ROW_HEIGHT) {
    unsigned index = page * ROWS + (unsigned)(y - ROW_START) / ROW_HEIGHT;
    selected = index == 0 ? 0 : index <= (unsigned)view.count
                                   ? view.rows[index - 1].pid : NO_SELECTION;
    status = "";
  }
  wm_damage_app_clients(&manager);
}

static void open(void) {
  if (!window) {
    selected = NO_SELECTION;
    confirmation = 0;
    page = 0;
    status = "Select a process to end it.";
    refresh();
  }
  system_open(&manager, &window, 536, 450);
}

static void close(window_t *w) { window = NULL; kfree(w); }

static app_t manager = {.name = "Task Manager", .icon = &icon_system, .open = open,
                        .render = render, .handle_event = handle,
                        .close = close, .changed = changed};

void task_manager_register(void) { app_register(&manager); }
