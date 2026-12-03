#include "system_ui.h"
#include "../../drivers/ata.h"
#include "../../drivers/pit.h"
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
#define HISTORY 60
#define NO_PERCENT 255U
#define CHART_READ 0x295D83
#define CHART_WRITE 0xA04B32
#define CHART_RAM 0x386B52

typedef struct {
  process_info_t rows[MAX_PROCESSES];
  uint8_t row_cpu[MAX_PROCESSES];
  int count, disk;
  uint8_t cpu_percent, kernel_percent;
  uint32_t ram_used, ram_total, disk_used, disk_total;
  uint32_t read_rate, write_rate;
  bool rates_ready;
  scheduler_cpu_ticks_t cpu;
  ata_io_stats_t io;
} snapshot_t;

typedef struct {
  uint32_t read_rate, write_rate;
  uint8_t cpu, ram;
  bool disk;
} sample_t;

static app_t manager;
static window_t *window;
static snapshot_t view;
static sample_t history[HISTORY];
static unsigned first, count;
static bool tracking, performance;
static uint32_t selected = NO_SELECTION, confirmation;
static unsigned page;
static char target_name[56];
static const char *status;

static const process_info_t *find(uint32_t pid) {
  for (int i = 0; i < view.count; ++i) {
    if (view.rows[i].pid == pid) return &view.rows[i];
  }
  return NULL;
}

/* Rounded share of a bounded scale, including volumes over 40 GiB.
 * The kernel has no 64-bit division runtime on i586. */
static unsigned share(uint32_t part, uint32_t whole, unsigned scale) {
  if (!whole) return 0;
  if (part >= whole) return scale;
  uint64_t target = (uint64_t)part * scale + whole / 2U;
  unsigned low = 0, high = scale;
  while (low < high) {
    unsigned mid = (low + high + 1U) / 2U;
    if ((uint64_t)whole * mid <= target) low = mid;
    else high = mid - 1U;
  }
  return low;
}

static uint32_t kib_per_second(uint32_t sectors, uint32_t ticks) {
  /* 512-byte sectors and 1000 ticks/s. Even the fastest supported PIO
   * mode cannot deliver 4 GiB between two adjacent samples. */
  if (sectors > (UINT32_MAX - ticks) / (PIT_FREQ / 2U)) return UINT32_MAX;
  return (sectors * (PIT_FREQ / 2U) + ticks / 2U) / ticks;
}

static void append_sample(const snapshot_t *s) {
  history[(first + count) % HISTORY] = (sample_t){
      s->read_rate, s->write_rate, s->cpu_percent,
      (uint8_t)share(s->ram_used, s->ram_total, 100), s->rates_ready};
  if (count == HISTORY) first = (first + 1U) % HISTORY;
  else ++count;
}

static bool refresh(void) {
  snapshot_t next = {0};
  next.count = process_list(next.rows, &next.cpu);
  uint32_t elapsed = next.cpu.total - view.cpu.total;
  if (tracking && elapsed < 750U) return false;
  heap_stats_t heap;
  heap_get_stats(&heap);
  next.ram_total = pmm_usable_kib();
  uint32_t free = page_frames_free() * 4U + heap.free_bytes / 1024U;
  next.ram_used = free < next.ram_total ? next.ram_total - free : 0;
  next.disk = gemfs_device();
  if (gemfs_space(&next.disk_total, &free))
    next.disk_used = next.disk_total - free;
  next.io = ata_io_stats(next.disk);

  next.cpu_percent = next.kernel_percent = NO_PERCENT;
  memset(next.row_cpu, NO_PERCENT, sizeof(next.row_cpu));
  if (tracking && elapsed && elapsed <= 2500U) {
    uint32_t idle = next.cpu.idle - view.cpu.idle;
    next.cpu_percent = share(elapsed - idle, elapsed, 100);
    next.kernel_percent = share(next.cpu.kernel - view.cpu.kernel, elapsed, 100);
    for (int i = 0; i < next.count; ++i) {
      const process_info_t *previous = find(next.rows[i].pid);
      if (previous) {
        next.row_cpu[i] = share(next.rows[i].cpu_ticks - previous->cpu_ticks, elapsed, 100);
      }
    }
    if (next.disk >= 0 && next.disk == view.disk) {
      next.read_rate = kib_per_second(next.io.read_sectors - view.io.read_sectors, elapsed);
      next.write_rate = kib_per_second(next.io.written_sectors - view.io.written_sectors, elapsed);
      next.rates_ready = true;
    }
    append_sample(&next);
  } else {
    first = count = 0;
  }
  view = next;
  tracking = true;
  if (page * ROWS > (unsigned)view.count) page = (unsigned)view.count / ROWS;
  return true;
}

static bool changed(void) {
  if (!window) return false;
  if (!window->visible || window->minimized) {
    tracking = false;
    return false;
  }
  if (!refresh()) return false;
  /* Preserve samples while another window covers the whole client. Its
   * move or close will repaint this window with the current sample. */
  rect_t client = window->client_rect;
  for (window_t *front = window->next; front; front = front->next) {
    if (front->visible && !front->minimized &&
        rect_contains(&front->frame_rect, client.x, client.y) &&
        rect_contains(&front->frame_rect, client.x + client.w - 1,
                      client.y + client.h - 1)) return false;
  }
  return true;
}

static char *percent_text(char *end, uint8_t value) {
  if (value == NO_PERCENT) return system_append(end, "--");
  return system_append(system_number(end, value, 10, 1), "%");
}

static void text_size(window_t *w, int x, int y, const char *text, int size,
                      uint32_t color, int width) {
  font_draw_text_fit(&w->ctx, w->client_rect.x + x, w->client_rect.y + y,
                     text, size, color, width);
}

static void draw_tabs(window_t *w) {
  system_fill(w, 12, 40, w->client_rect.w - 24, 1, UI_RULE);
  system_fill(w, performance ? 111 : 12, 9, performance ? 119 : 96, 31, UI_PAPER_SHADED);
  system_fill(w, performance ? 111 : 12, 38, performance ? 119 : 96, 2, UI_ACCENT);
  system_text(w, 22, 16, "Processes", performance ? UI_MUTED : UI_INK);
  system_text(w, 121, 16, "Performance", performance ? UI_INK : UI_MUTED);
}

static void draw_row(window_t *w, int y, uint32_t pid,
                     const char *name, const char *state, uint32_t kib, uint8_t cpu) {
  if (pid == selected) {
    system_fill(w, 12, y, w->client_rect.w - 24, ROW_HEIGHT, UI_SELECTION);
  } else if ((y - ROW_START) / ROW_HEIGHT % 2) {
    system_fill(w, 12, y, w->client_rect.w - 24, ROW_HEIGHT, UI_PAPER_SHADED);
  }
  char number[22];
  system_number(number, pid, 10, 1);
  system_text(w, 16, y + 2, number, UI_INK);
  text_size(w, 88, y + 2, name, 14, UI_INK, 243);
  system_text(w, 343, y + 2, state, UI_MUTED);
  percent_text(number, cpu);
  system_text(w, 461, y + 2, number, UI_INK);
  if (pid) {
    system_number(number, kib, 10, 1);
    system_text(w, 533, y + 2, number, UI_INK);
  }
}

static void draw_processes(window_t *w) {
  char line[80];
  char *end = percent_text(system_append(line, "CPU  "), view.cpu_percent);
  end = system_append(end, "     Usable RAM  ");
  end = percent_text(end, share(view.ram_used, view.ram_total, 100));
  end = system_append(end, "     Processes  ");
  system_number(end, (unsigned)view.count, 10, 1);
  system_text(w, 16, 48, line, UI_MUTED);
  system_fill(w, 12, 70, w->client_rect.w - 24, 25, UI_PAPER_SHADED);
  system_text(w, 16, 75, "PID", UI_MUTED);
  system_text(w, 88, 75, "Program", UI_MUTED);
  system_text(w, 343, 75, "State", UI_MUTED);
  system_text(w, 461, 75, "CPU", UI_MUTED);
  system_text(w, 533, 75, "RAM (KiB)", UI_MUTED);
  for (unsigned row = 0; row < ROWS; ++row) {
    unsigned index = page * ROWS + row;
    if (index > (unsigned)view.count) break;
    int y = ROW_START + (int)row * ROW_HEIGHT;
    if (index == 0) {
      draw_row(w, y, 0, "GemOS kernel and desktop", "Protected", 0, view.kernel_percent);
    } else {
      const process_info_t *p = &view.rows[index - 1];
      const char *state = p->stop_protected ? "Protected" :
                          p->state == PROC_BLOCKED ? "Waiting" : "Runnable";
      draw_row(w, y, p->pid, p->name, state, p->user_kib, view.row_cpu[index - 1]);
    }
  }
  if (confirmation) {
    char prompt[120];
    end = system_append(prompt, "End ");
    end = system_append(end, target_name);
    end = system_append(end, " (PID ");
    end = system_number(end, confirmation, 10, 1);
    system_append(end, ")? Unsaved work may be lost.");
    system_text(w, 16, 347, prompt, UI_ERROR);
    system_button(w, 16, 372, 110, "Confirm end");
    system_button(w, 136, 372, 86, "Cancel");
  } else {
    system_text(w, 16, 347, status, UI_MUTED);
    system_button(w, 16, 372, 110, "End process");
    if (page) system_button(w, 365, 372, 74, "Previous");
    if ((page + 1) * ROWS <= (unsigned)view.count) system_button(w, 449, 372, 62, "Next");
  }
}

typedef enum { PLOT_CPU, PLOT_RAM, PLOT_READ, PLOT_WRITE } series_t;

static void draw_chart_line(window_t *w, rect_t plot, series_t series,
                            uint32_t top, uint32_t color) {
  bool have_previous = false;
  int last_x = 0, last_y = 0;
  plot.x += w->client_rect.x;
  plot.y += w->client_rect.y;
  for (unsigned i = 0; i < count; ++i) {
    const sample_t *s = &history[(first + i) % HISTORY];
    if (series >= PLOT_READ && !s->disk) {
      have_previous = false;
      continue;
    }
    uint32_t value = series == PLOT_CPU ? s->cpu : series == PLOT_RAM ? s->ram :
                     series == PLOT_READ ? s->read_rate : s->write_rate;
    int x = plot.x + (int)(HISTORY - count + i) * (plot.w - 1) / (HISTORY - 1);
    int y = plot.y + plot.h - 1 - (int)share(value, top, plot.h - 1);
    gfx_draw_line(&w->ctx, have_previous ? last_x : x, have_previous ? last_y : y,
                  x, y, color);
    last_x = x;
    last_y = y;
    have_previous = true;
  }
}

static rect_t chart_grid(window_t *w, int y, const char *ceiling) {
  rect_t r = {290, y + 18, w->client_rect.w - 306, 68};
  system_fill(w, r.x - 1, r.y - 1, r.w + 2, r.h + 2, UI_RULE);
  system_fill(w, r.x, r.y, r.w, r.h, UI_PAPER);
  for (int row = 1; row < 4; ++row)
    system_fill(w, r.x, r.y + row * r.h / 4, r.w, 1, UI_PAPER_SHADED);
  for (int col = 1; col < 6; ++col)
    system_fill(w, r.x + col * r.w / 6, r.y, 1, r.h, UI_PAPER_SHADED);
  system_text(w, r.x, y - 2, ceiling, UI_MUTED);
  return r;
}

static void draw_performance(window_t *w) {
  char text[82];
  system_fill(w, 12, 48, w->client_rect.w - 24, 104, UI_PAPER_SHADED);
  system_fill(w, 12, 160, w->client_rect.w - 24, 104, UI_PAPER_SHADED);
  system_fill(w, 12, 272, w->client_rect.w - 24, 115, UI_PAPER_SHADED);

  system_text(w, 22, 57, "CPU", UI_INK);
  percent_text(text, view.cpu_percent);
  text_size(w, 22, 76, text, 29, UI_INK, 240);
  system_text(w, 22, 117, "Time outside idle", UI_MUTED);
  draw_chart_line(w, chart_grid(w, 54, "100%"), PLOT_CPU, 100, UI_ACCENT);

  system_text(w, 22, 169, "Usable RAM", UI_INK);
  percent_text(text, share(view.ram_used, view.ram_total, 100));
  text_size(w, 22, 188, text, 29, UI_INK, 240);
  char *end = system_mib(system_append(text, "Used "), view.ram_used);
  end = system_mib(system_append(end, " / "), view.ram_total);
  system_append(end, " MiB");
  system_text(w, 22, 226, text, UI_MUTED);
  system_append(system_mib(system_append(text, "Free "), view.ram_total - view.ram_used), " MiB");
  system_text(w, 22, 244, text, UI_MUTED);
  draw_chart_line(w, chart_grid(w, 166, "100%"), PLOT_RAM, 100, CHART_RAM);

  system_text(w, 22, 281, "System disk (ATA)", UI_INK);
  if (view.rates_ready) {
    end = system_number(system_append(text, "Read    "), view.read_rate, 10, 1);
    system_append(end, " KiB/s");
    system_text(w, 22, 301, text, CHART_READ);
    end = system_number(system_append(text, "Write   "), view.write_rate, 10, 1);
    system_append(end, " KiB/s");
    system_text(w, 22, 320, text, CHART_WRITE);
  } else {
    system_text(w, 22, 305, view.disk < 0 ? "Transfer unavailable" : "Waiting for a sample", UI_MUTED);
  }
  if (view.disk_total) {
    end = system_mib(system_append(text, "GemFS   "), view.disk_used);
    end = system_mib(system_append(end, " / "), view.disk_total);
    system_append(percent_text(system_append(end, " MiB ("), share(view.disk_used, view.disk_total, 100)), ")");
    system_text(w, 22, 351, text, UI_INK);
  } else {
    system_text(w, 22, 351, "GemFS unavailable", UI_MUTED);
  }
  uint32_t top = 64;
  for (unsigned i = 0; i < count; ++i) {
    const sample_t *s = &history[(first + i) % HISTORY];
    uint32_t max = s->read_rate > s->write_rate ? s->read_rate : s->write_rate;
    while (top < max) top = top <= UINT32_MAX / 2U ? top * 2U : UINT32_MAX;
  }
  system_append(system_number(text, top, 10, 1), " KiB/s");
  rect_t disk = chart_grid(w, 278, text);
  draw_chart_line(w, disk, PLOT_READ, top, CHART_READ);
  draw_chart_line(w, disk, PLOT_WRITE, top, CHART_WRITE);
  system_text(w, 14, 396, "History: up to 60 samples, about 1 s apart", UI_MUTED);
  system_text(w, w->client_rect.w - 71, 396, "Newest", UI_MUTED);
}

static void render(window_t *w) {
  system_fill(w, 0, 0, w->client_rect.w, w->client_rect.h, UI_PAPER);
  draw_tabs(w);
  if (performance) draw_performance(w);
  else draw_processes(w);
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
}

static void handle(window_t *w, event_t *event) {
  int x, y;
  if (event->type == EVENT_KEY_PRESS && confirmation &&
      event->data.key.character == GEMOS_KEY_ESC) {
    confirmation = 0;
  } else if (!system_click(w, event, &x, &y)) {
    return;
  } else if (!confirmation && y >= 9 && y < 40 && x >= 12 && x < 230) {
    performance = x >= 111;
  } else if (performance) {
    return;
  } else if (y >= 372 && y < 402) {
    if (x >= 16 && x < 126) {
      if (confirmation) confirm_stop();
      else ask_to_stop();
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
    performance = tracking = false;
    status = "Select a process to end it.";
    refresh();
  }
  system_open(&manager, &window, 628, 450);
}

static void close(window_t *w) { window = NULL; kfree(w); }

static app_t manager = {.name = "Task Manager", .icon = &icon_system, .open = open,
                        .render = render, .handle_event = handle,
                        .close = close, .changed = changed};

void task_manager_register(void) { app_register(&manager); }
