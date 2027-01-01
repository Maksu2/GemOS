#include "zones.h"
#include "../../drivers/ata.h"
#include "../../drivers/pit.h"
#include "../../drivers/serial.h"
#include "../../kernel/app/app_manager.h"
#include "../../kernel/fs/gemfs.h"
#include "../../kernel/gfx/icons.h"
#include "../../kernel/gui/wm/wm.h"
#include "../../kernel/include/heap.h"
#include "../../kernel/memory/pmm.h"
#include "../../kernel/process.h"
#include "../../kernel/gfx/primitives.h"
#include "../../kernel/include/gui_loop.h"
#include <gemos/console_abi.h>
#include "../../kernel/ui/palette.h"
#include "../../kernel/ui/ui_scale.h"
#include <string.h>

#define NO_SELECTION 0xffffffffU
#define HISTORY 60
#define NO_PERCENT 255U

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
static unsigned scroll;
static char target_name[56];
static zones_t zones;
enum { TAB = 1, END = 3, ROW = 10 };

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
  if (value == NO_PERCENT) return system_append(end, "–");
  return system_append(system_number(end, value, 10, 1), "%");
}

/* Programs by their file: the same sign and name as in the dock */
static void known(const process_info_t *p, const icon_t **icon, const char **name) {
  static const struct { const char *file, *name; const icon_t *icon; } list[] = {
      {"EXPLORER.ELF", T("Files"), &icon_files}, {"UTEXTEDIT.ELF", T("Editor"), &icon_textedit},
      {"UTERM.ELF", T("Terminal"), &icon_terminal}, {"RICHTEXT.ELF", T("Rich Text"), &icon_richtext},
      {"PAINT.ELF", T("Paint"), &icon_paint}, {"PHOTOS.ELF", T("Photos"), &icon_photos},
      {"VERSIONS.ELF", T("Versions"), &icon_versions}, {"SETUP.ELF", T("Install GemOS"), &icon_setup}};
  const char *leaf = strrchr(p->name, '/');
  leaf = leaf ? leaf + 1 : p->name;
  *icon = &icon_package;
  *name = p->name;
  for (unsigned i = 0; i < sizeof(list) / sizeof(list[0]); ++i)
    if (!strcmp(leaf, list[i].file)) { *icon = list[i].icon; *name = list[i].name; }
}

static unsigned rows_that_fit(const window_t *w) {
  int room = w->frame_rect.h - 48 - 24 - 52;
  return room > 32 ? (unsigned)room / 32U : 1U;
}

static void draw_row(window_t *w, int y, uint32_t pid, const icon_t *icon, const char *name,
                     uint32_t kib, uint8_t cpu, int zone) {
  gfx_context_t *ctx = &w->ctx;
  rect_t f = w->frame_rect, r = {f.x + 10, y, f.w - 20, 30};
  bool lit = pid && pid == selected;
  ui_row(ctx, r, lit ? GEMOS_LOOK_CHOSEN : 0, zone ? zones_add(&zones, zone, r) : 0);
  icon_draw(ctx, r.x + 10, y + 5, 20, icon);
  font_label(ctx, (rect_t){r.x + 40, y, f.w - 290, 30}, name, lit ? UI_STRONG : UI_TEXT, UI_INK, 0);
  char text[24];
  if (pid) system_number(text, pid, 10, 1);
  else strcpy(text, "–");
  font_label(ctx, (rect_t){f.x + f.w - 302, y, 90, 30}, text, UI_TEXT, UI_MUTED, 2);
  percent_text(text, cpu);
  font_label(ctx, (rect_t){f.x + f.w - 214, y, 90, 30}, text, UI_TEXT, UI_INK, 2);
  system_size(text, kib);
  font_label(ctx, (rect_t){f.x + f.w - 120, y, 90, 30}, text, UI_TEXT, UI_INK, 2);
}

static void draw_processes(window_t *w) {
  gfx_context_t *ctx = &w->ctx;
  rect_t f = w->frame_rect;
  int y = f.y + 48;
  font_label(ctx, (rect_t){f.x + 20, y, 160, 22}, T("Process"), UI_SMALL, UI_MUTED, 0);
  font_label(ctx, (rect_t){f.x + f.w - 302, y, 90, 22}, "PID", UI_SMALL, UI_MUTED, 2);
  font_label(ctx, (rect_t){f.x + f.w - 214, y, 90, 22}, "CPU", UI_SMALL, UI_MUTED, 2);
  font_label(ctx, (rect_t){f.x + f.w - 120, y, 90, 22}, T("Memory"), UI_SMALL, UI_MUTED, 2);
  unsigned fit = rows_that_fit(w), total = (unsigned)view.count + 1U;
  if (scroll + fit > total) scroll = total > fit ? total - fit : 0;
  y += 24;
  for (unsigned i = scroll; i < total && i < scroll + fit; ++i, y += 32) {
    if (!i) {
      uint32_t programs = 0;
      for (int n = 0; n < view.count; ++n) programs += view.rows[n].user_kib;
      draw_row(w, y, 0, &icon_system, T("GemOS and the desktop"),
               view.ram_used > programs ? view.ram_used - programs : 0, view.kernel_percent, 0);
      continue;
    }
    const process_info_t *p = &view.rows[i - 1];
    const icon_t *icon;
    const char *name;
    known(p, &icon, &name);
    draw_row(w, y, p->pid, icon, name, p->user_kib, view.row_cpu[i - 1], ROW + (int)i);
  }
  const process_info_t *p = find(selected);
  int width = ui_button_width(T("End"));
  rect_t r = {f.x + f.w - 18 - width, f.y + f.h - 44, width, UI_CONTROL_HEIGHT};
  bool off = !p || p->stop_protected;
  ui_button(ctx, r, T("End"), GEMOS_LOOK_ASKS | (off ? GEMOS_LOOK_OFF : 0),
            off ? 0 : zones_add(&zones, END, r));
}

typedef enum { PLOT_CPU, PLOT_RAM, PLOT_DISK } series_t;

static uint32_t value_of(const sample_t *s, series_t series) {
  return series == PLOT_CPU ? s->cpu : series == PLOT_RAM ? s->ram : s->read_rate + s->write_rate;
}

/* A line over a wash, a second a step, now at the right */
static void plot(window_t *w, rect_t box, series_t series, uint32_t top) {
  gfx_context_t part = w->ctx;
  rect_t px = {box.x * ui_scale, box.y * ui_scale, box.w * ui_scale, box.h * ui_scale};
  ui_round_fill(&w->ctx, box, 9, UI_SIDE);
  if (count < 2 || !rect_intersect(&px, &w->ctx.clip_rect, &part.clip_rect)) return;
  rect_t clip = part.clip_rect;
  uint32_t ink = ui_color(UI_ACCENT);
  int floor = px.y + px.h, height = px.h - 24 * ui_scale, steps = HISTORY - 1, half = ui_scale;
  int from = (int)(HISTORY - count), before = -1;
  for (int x = clip.x; x < clip.x + clip.w; ++x) {
    int at = (x - px.x) * steps * 64 / (px.w - 1), i = at >> 6;
    if (i < from) continue;
    if (i >= steps) { i = steps - 1; at = steps * 64; }
    const sample_t *a = &history[(first + (unsigned)(i - from)) % HISTORY];
    const sample_t *b = &history[(first + (unsigned)(i + 1 - from)) % HISTORY];
    int va = (int)share(value_of(a, series), top, 1024), vb = (int)share(value_of(b, series), top, 1024);
    int y = floor - 2 * ui_scale - (va * 64 + (vb - va) * (at - i * 64)) / 64 * height / 1024;
    int y0 = before >= 0 && before < y ? before : y, y1 = before > y ? before : y;
    before = y;
    for (int j = y0 - half; j < floor; ++j)
      aa_blend_pixel(&part, x, j, ink, j <= y1 + half - 1 ? 255 : 36);
  }
}

static void draw_load(window_t *w) {
  gfx_context_t *ctx = &w->ctx;
  rect_t f = w->frame_rect;
  int height = (f.h - 58) / 3;
  uint32_t ceiling = 256;
  for (unsigned i = 0; i < count; ++i)
    while (ceiling < value_of(&history[(first + i) % HISTORY], PLOT_DISK) && ceiling < 1U << 30) ceiling *= 2;
  static const char *const names[] = {T("Processor"), T("Memory"), T("Disk")};
  for (int i = 0; i < 3; ++i) {
    char big[40], small[64], amount[16], all[16];
    int y = f.y + 46 + i * height;
    small[0] = '\0';
    if (i == 0) {
      percent_text(big, view.cpu_percent);
      system_number(system_append(small, T("% programs") "\2"), (unsigned)view.count, 10, 1);
    } else if (i == 1) {
      percent_text(big, (uint8_t)share(view.ram_used, view.ram_total, 100));
      system_size(amount, view.ram_used);
      system_size(all, view.ram_total);
      system_append(system_append(system_append(system_append(small, T("% of %") "\2"), amount), "\2"), all);
    } else {
      if (view.rates_ready) system_append(system_number(big, view.read_rate + view.write_rate, 10, 1), " KB/s");
      else strcpy(big, "–");
      system_size(amount, view.disk_total - view.disk_used);
      if (view.disk_total) system_append(system_append(small, T("% free") "\2"), amount);
    }
    font_label(ctx, (rect_t){f.x + 22, y + 6, 150, 20}, names[i], UI_STRONG, UI_MUTED, 0);
    font_label(ctx, (rect_t){f.x + 22, y + 28, 170, 28}, big, UI_HEAD, UI_INK, 0);
    font_label(ctx, (rect_t){f.x + 22, y + 58, 172, 18}, small, UI_SMALL, UI_MUTED, 0);
    plot(w, (rect_t){f.x + 196, y + 4, f.w - 214, height - 16}, (series_t)i, i == 2 ? ceiling : 100);
  }
}

static void render(window_t *w) {
  gfx_context_t *ctx = &w->ctx;
  rect_t f = w->frame_rect;
  zones_begin(&zones, w);
  gfx_fill_rect(ctx, f.x, f.y, f.w, f.h, UI_PAPER);
  font_label(ctx, (rect_t){f.x + 20, f.y, 120, UI_BAR_HEIGHT}, T("Tasks"), UI_STRONG, UI_MUTED, 0);
  rect_t tabs = {f.x + (f.w - 200) / 2, f.y + 6, 200, UI_CONTROL_HEIGHT};
  ui_round_fill(ctx, tabs, UI_CONTROL_RADIUS, UI_BUTTON);
  for (int i = 0; i < 2; ++i) {
    rect_t r = {tabs.x + i * 100, tabs.y, 100, tabs.h};
    ui_segment(ctx, r, i ? T("Load") : T("Processes"), performance == (i == 1) ? GEMOS_LOOK_CHOSEN : 0,
               zones_add(&zones, TAB + i, r));
  }
  if (performance) draw_load(w);
  else draw_processes(w);
  if (confirmation) {
    char title[96];
    system_append(system_append(title, T("End %?") "\2"), ui_words(target_name));
    system_question(&zones, GEMOS_SIGN_WARN, true, title, T("What it has not saved will be lost."), T("End"));
  }
}

static void ask_to_stop(void) {
  const process_info_t *p = find(selected);
  if (!p || p->stop_protected) return;
  const icon_t *icon;
  const char *name;
  known(p, &icon, &name);
  confirmation = p->pid;
  strncpy(target_name, name, sizeof(target_name) - 1U);
  serial_print("[TASKS] Confirmation requested for PID=");
  serial_print_dec(confirmation);
  serial_print("\n");
}

static void confirm_stop(void) {
  if (process_request_stop(confirmation)) {
    serial_print("[TASKS] Stop requested for PID=");
    serial_print_dec(confirmation);
    serial_print("\n");
  } else {
    serial_print("[TASKS] Confirmed process is gone\n");
  }
  confirmation = 0;
  selected = NO_SELECTION;
}

static void handle(window_t *w, event_t *event) {
  int hit = zones_event(&zones, event);
  if (event->type == EVENT_KEY_PRESS) {
    uint32_t key = event->data.key.character;
    if (confirmation) {
      if (key == GEMOS_KEY_ESC) confirmation = 0;
      else if (key == GEMOS_KEY_ENTER) confirm_stop();
      else return;
    } else if (key == GEMOS_KEY_DELETE) ask_to_stop();
    else if (key == GEMOS_KEY_PAGE_DOWN) scroll += rows_that_fit(w);
    else if (key == GEMOS_KEY_PAGE_UP) scroll = scroll > rows_that_fit(w) ? scroll - rows_that_fit(w) : 0;
    else if (key == GEMOS_KEY_UP || key == GEMOS_KEY_DOWN) {
      int i = 0;
      while (i < view.count && view.rows[i].pid != selected) ++i;
      if (i == view.count) i = key == GEMOS_KEY_UP ? 1 : -1;
      i += key == GEMOS_KEY_UP ? -1 : 1;
      if (i < 0 || i >= view.count) return;
      selected = view.rows[i].pid;
      if ((unsigned)i + 1U < scroll) scroll = (unsigned)i + 1U;
      if ((unsigned)i + 2U > scroll + rows_that_fit(w)) scroll = (unsigned)i + 2U - rows_that_fit(w);
    } else return;
  } else if (!hit) return;
  else if (hit == ZONE_YES) confirm_stop();
  else if (hit == ZONE_NO) confirmation = 0;
  else if (hit == END) ask_to_stop();
  else if (hit < END) performance = hit == TAB + 1;
  else if (hit - ROW <= view.count) selected = view.rows[hit - ROW - 1].pid;
  wm_damage_app_clients(&manager);
}

static bool bar_control(window_t *w, int x, int y) { (void)w; return zones_bar_control(&zones, x, y); }

static void open(void) {
  if (!window) {
    selected = NO_SELECTION;
    confirmation = 0;
    scroll = 0;
    performance = tracking = false;
    refresh();
  }
  window_t *w = system_open(&manager, &window, T("Tasks"), 540, 420, WINDOW_FLAG_UNIFIED);
  if (w) w->bar_control = bar_control;
}

static void close(window_t *w) { window = NULL; kfree(w); }

static app_t manager = {.name = "Task Manager", .icon = &icon_task, .open = open,
                        .render = render, .handle_event = handle,
                        .close = close, .changed = changed};

void task_manager_register(void) { app_register(&manager); }
