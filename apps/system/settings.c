#include "zones.h"
#include "../../drivers/ata.h"
#include "../../drivers/atapi.h"
#include "../../drivers/pci.h"
#include "../../drivers/rtc.h"
#include "../../drivers/serial.h"
#include "../../drivers/vbe.h"
#include "../../kernel/app/app_manager.h"
#include "../../kernel/fs/disk_work.h"
#include "../../kernel/fs/gemfs.h"
#include "../../kernel/gfx/primitives.h"
#include "../../kernel/gui/desktop.h"
#include "../../kernel/gui/topbar/topbar.h"
#include "../../kernel/gui/wallpaper.h"
#include "../../kernel/gui/wm/wm.h"
#include "../../kernel/include/heap.h"
#include "../../kernel/memory/pmm.h"
#include "../../kernel/ui/choices.h"
#include "../../kernel/ui/palette.h"
#include <gemos/console_abi.h>
#include <gemos/syscall_abi.h>
#include <string.h>

#define SIDE 158

enum { LOOK, CLOCK, LANGUAGE, COMPUTER, ABOUT, SECTIONS };
enum { SECTION = 1, STONE = 10, LIGHT = 20, PLAIN = 22, PICTURE = 23, OTHER = 24,
       WHEEL = 30, SET = 50, SPEAK = 60 };
enum { DAY, MONTH, YEAR, HOUR, MINUTE };

static app_t settings;
static window_t *window;
static zones_t zones;
static int section;
static rtc_date_t date;
static bool date_touched;
static const char *note;

static void refresh(void) { wm_damage_app_clients(&settings); }

/* ---- Look ---- */

static void clear_wallpaper(const void *unused) {
  (void)unused;
  if (wallpaper_clear() != GEMOS_OK) note = T("This did not reach the disk");
  refresh();
}

static void caption(gfx_context_t *ctx, int x, int y, const char *text) {
  font_label(ctx, (rect_t){x, y, 300, 18}, text, UI_STRONG, UI_INK, 0);
}

static void draw_look(window_t *w, int x, int y) {
  static const char *const stones[] = {T("Emerald"), T("Sapphire"), T("Ruby"), T("Amethyst"), T("Amber"), T("Onyx")};
  gfx_context_t *ctx = &w->ctx;
  caption(ctx, x, y, T("Colour"));
  y += 26;
  for (unsigned i = 0; i < UI_STONES; ++i) {
    int a = x + (int)i * 46;
    int state = zones_add(&zones, STONE + (int)i, (rect_t){a - 3, y - 3, 40, 40});
    if (ui_stone() == i) ui_round_ring(ctx, (rect_t){a - 1, y - 1, 36, 36}, 18, 2, UI_ACCENT);
    int r = state ? 14 : 13;
    ui_round_fill(ctx, (rect_t){a + 17 - r, y + 17 - r, 2 * r, 2 * r}, r, ui_stone_color(i));
  }
  font_label(ctx, (rect_t){x + 280, y, 100, 34}, stones[ui_stone()], UI_TEXT, UI_MUTED, 0);
  y += 56;
  caption(ctx, x, y, T("Brightness"));
  y += 26;
  ui_round_fill(ctx, (rect_t){x, y, 200, UI_CONTROL_HEIGHT}, UI_CONTROL_RADIUS, UI_BUTTON);
  for (int i = 0; i < 2; ++i) {
    rect_t r = {x + i * 100, y, 100, UI_CONTROL_HEIGHT};
    ui_segment(ctx, r, i ? T("Dark") : T("Light"), ui_dark() == (i == 1) ? GEMOS_LOOK_CHOSEN : 0,
               zones_add(&zones, LIGHT + i, r));
  }
  y += 50;
  caption(ctx, x, y, T("Wallpaper"));
  y += 26;
  for (int i = 0; i < (desktop_has_picture() ? 2 : 1); ++i) {
    rect_t r = {x + i * 124, y, 112, 74};
    bool lit = desktop_has_picture() == (i == 1);
    (void)zones_add(&zones, PLAIN + i, (rect_t){r.x, r.y, r.w, 98});
    if (lit) ui_round_ring(ctx, (rect_t){r.x - 4, r.y - 4, 120, 82}, 11, 2, UI_ACCENT);
    if (i) desktop_draw_small(ctx, r);
    else gfx_gradient_rect_v(ctx, r.x, r.y, r.w, r.h, UI_TOP, UI_BOTTOM);
    font_label(ctx, (rect_t){r.x, r.y + 80, r.w, 20}, i ? T("Your picture") : T("Colour only"),
               lit ? UI_STRONG : UI_TEXT, UI_INK, 1);
  }
  y += 112;
  int width = ui_button_width(T("Another picture"));
  rect_t r = {x, y, width, UI_CONTROL_HEIGHT};
  ui_button(ctx, r, T("Another picture"), 0, zones_add(&zones, OTHER, r));
  if (note) font_label(ctx, (rect_t){x + width + 14, y, 240, r.h}, note, UI_SMALL, UI_MUTED, 0);
}

/* ---- Date and time ---- */

static unsigned days_in(unsigned year, unsigned month) {
  static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
  return days[(month - 1) % 12] + (month == 2 && leap ? 1U : 0U);
}

static void turn(int wheel, int by) {
  int day = date.day, month = date.month, year = date.year;
  switch (wheel) {
  case DAY: {
    int all = (int)days_in(date.year, date.month);
    day = (day - 1 + by + all) % all + 1;
    break;
  }
  case MONTH: month = (month - 1 + by + 12) % 12 + 1; break;
  case YEAR: if (year + by >= 2000 && year + by <= (int)rtc_max_year()) year += by; break;
  case HOUR: date.hour = (uint8_t)((date.hour + by + 24) % 24); break;
  default: date.minute = (uint8_t)((date.minute + by + 60) % 60); break;
  }
  int last = (int)days_in((unsigned)year, (unsigned)month);
  date.day = (uint8_t)(day > last ? last : day);
  date.month = (uint8_t)month;
  date.year = (uint16_t)year;
  date_touched = true;
  note = NULL;
}

static void wheel(window_t *w, int id, int x, int y, int width, const char *text) {
  gfx_context_t *ctx = &w->ctx;
  rect_t box = {x, y, width, 30};
  ui_field(ctx, box, text, 0, 0);
  for (int i = 0; i < 2; ++i) {
    rect_t r = {x + width - 46 + i * 21, y + 4, 22, 22};
    ui_tool(ctx, r, i ? GEMOS_SIGN_MIN : GEMOS_SIGN_PLUS, 0, zones_add(&zones, WHEEL + id * 2 + i, r));
  }
}

static void draw_clock(window_t *w, int x, int y) {
  static const char *const months[] = {T("January"), T("February"), T("March"), T("April"), T("May"), T("June"),
                                       T("July"), T("August"), T("September"), T("October"), T("November"), T("December")};
  gfx_context_t *ctx = &w->ctx;
  if (!date_touched && rtc_read(&date) == RTC_UNSET) date = (rtc_date_t){2027, 1, 1, 12, 0, 0};
  char text[40], *end = system_number(text, date.hour, 10, 1);
  *end++ = ':';
  system_number(end, date.minute, 10, 2);
  font_label(ctx, (rect_t){x, y, 300, 28}, text, UI_HEAD, UI_INK, 0);
  shell_date_text(text, date.year, date.month, date.day);
  font_label(ctx, (rect_t){x, y + 30, 300, 22}, text, UI_TEXT, UI_MUTED, 0);
  y += 72;
  caption(ctx, x, y, T("Date"));
  y += 26;
  system_number(text, date.day, 10, 1);
  wheel(w, DAY, x, y, 88, text);
  wheel(w, MONTH, x + 96, y, 140, months[(date.month - 1) % 12]);
  system_number(text, date.year, 10, 4);
  wheel(w, YEAR, x + 244, y, 108, text);
  y += 48;
  caption(ctx, x, y, T("Time"));
  y += 26;
  system_number(text, date.hour, 10, 2);
  wheel(w, HOUR, x, y, 88, text);
  system_number(text, date.minute, 10, 2);
  wheel(w, MINUTE, x + 96, y, 88, text);
  y += 48;
  font_label(ctx, (rect_t){x, y, 360, 20}, note ? note : T("The clock keeps going when the computer is off."),
             UI_SMALL, UI_MUTED, 0);
  rect_t f = w->frame_rect;
  int width = ui_button_width(T("Set"));
  rect_t r = {f.x + f.w - 28 - width, f.y + f.h - 46, width, UI_CONTROL_HEIGHT};
  ui_button(ctx, r, T("Set"), GEMOS_LOOK_MAIN | (date_touched ? 0 : GEMOS_LOOK_OFF),
            date_touched ? zones_add(&zones, SET, r) : 0);
}

static void set_clock(void) {
  date.second = 0;
  rtc_source_t result = rtc_set(&date);
  note = result == RTC_HARDWARE ? T("The clock is set.") :
         result == RTC_SESSION ? T("Set until the computer is turned off: its clock did not take it.") :
                                 T("This computer cannot hold that date.");
  serial_print(result == RTC_HARDWARE ? "[RTC] Date/time written and read back\n" :
               result == RTC_SESSION ? "[RTC] Date/time set for this session\n" :
                                       "[RTC] Rejected invalid date/time\n");
  if (result != RTC_UNSET) date_touched = false;
  shell_tick();
}

/* ---- This computer ---- */

static char processor[49], display[48], usb[24];
static unsigned pci_count;

static void cpuid(uint32_t leaf, uint32_t regs[4]) {
  __asm__ volatile("cpuid" : "=a"(regs[0]), "=b"(regs[1]), "=c"(regs[2]), "=d"(regs[3])
                   : "a"(leaf), "c"(0));
}

static void read_processor(void) {
  uint32_t regs[4];
  char brand[49] = "";
  cpuid(0x80000000U, regs);
  if (regs[0] >= 0x80000004U) {
    for (unsigned i = 0; i < 3; ++i) {
      cpuid(0x80000002U + i, regs);
      memcpy(brand + 16 * i, regs, 16);
    }
  }
  const char *from = brand;
  while (*from == ' ') ++from;
  if (!*from) {
    cpuid(0, regs);
    memcpy(brand, &regs[1], 4);
    memcpy(brand + 4, &regs[3], 4);
    memcpy(brand + 8, &regs[2], 4);
    brand[12] = '\0';
    from = brand;
  }
  strcpy(processor, from);
}

static int look_at(const pci_device_t *d, void *unused) {
  static const struct { uint16_t vendor; const char *name; } makers[] = {
      {0x5333, "S3"}, {0x1002, "ATI"}, {0x10de, "NVIDIA"}, {0x8086, "Intel"}, {0x102b, "Matrox"},
      {0x1023, "Trident"}, {0x1013, "Cirrus Logic"}, {0x10c8, "NeoMagic"}, {0x102c, "Chips"},
      {0x1039, "SiS"}, {0x121a, "3dfx"}, {0x1234, "QEMU"}, {0x15ad, "VMware"}};
  (void)unused;
  ++pci_count;
  if (d->class_code == 3 && !display[0]) {
    char *end = display;
    for (unsigned i = 0; i < sizeof(makers) / sizeof(makers[0]); ++i)
      if (makers[i].vendor == d->vendor) end = system_append(end, makers[i].name);
    if (d->vendor == 0x5333 && d->device_id == 0x8c01) system_append(end, " ViRGE/MX");
    else if (d->vendor == 0x5333 && d->device_id == 0x8c03) system_append(end, " ViRGE/MX+");
    else if (d->vendor != 0x1234) {
      if (end != display) *end++ = ' ';
      end = system_number(end, d->vendor, 16, 4);
      *end++ = ':';
      system_number(end, d->device_id, 16, 4);
    }
  } else if (d->class_code == 0x0c && d->subclass == 3) {
    const char *kind = d->prog_if == 0x10 ? "OHCI" : d->prog_if == 0 ? "UHCI" : d->prog_if == 0x20 ? "EHCI" : "USB";
    if (!strstr(usb, kind) && strlen(usb) < 16) {
      if (usb[0]) strcpy(usb + strlen(usb), ", ");
      strcpy(usb + strlen(usb), kind);
    }
  }
  return 0;
}

static void fact(window_t *w, int row, int x, int y, const char *name, const char *value, const char *more) {
  gfx_context_t *ctx = &w->ctx;
  rect_t f = w->frame_rect;
  int width = f.x + f.w - 28 - x;
  y += row * 38;
  if (row) ui_rule(ctx, x, y - 5, width);
  int used = more ? font_text_width(more, UI_TEXT) + 12 : 0;
  font_label(ctx, (rect_t){x, y, 116, 28}, name, UI_TEXT, UI_MUTED, 0);
  font_label(ctx, (rect_t){x + 120, y, width - 120 - used, 28}, value, UI_STRONG, UI_INK, 0);
  if (more) font_label(ctx, (rect_t){x, y, width, 28}, more, UI_TEXT, UI_MUTED, 2);
}

static void draw_computer(window_t *w, int x, int y) {
  char text[96], more[64], *end;
  int row = 0;
  fact(w, row++, x, y, T("Processor"), processor, NULL);
  system_size(text, pmm_usable_kib());
  fact(w, row++, x, y, T("Memory"), text, NULL);
  end = system_number(system_append(more, T("% × %, % bits") "\2"), vbe_get_width(), 10, 1);
  end = system_number(system_append(end, "\2"), vbe_get_height(), 10, 1);
  system_number(system_append(end, "\2"), vbe_get_bpp(), 10, 1);
  fact(w, row++, x, y, T("Screen"), display[0] ? display : "VESA", more);
  for (int i = 0; i < ATA_MAX_DEVICES; ++i) {
    const ata_device_t *drive = ata_get_device(i);
    if (!drive || row > 6) continue;
    uint32_t total, free;
    bool ours = i == gemfs_device() && gemfs_space(&total, &free);
    end = system_size(text, drive->sectors / 2);
    system_append(system_append(end, ", "), drive->model);
    if (ours) {
      char amount[16];
      system_size(amount, free);
      system_append(system_append(more, T("% free") "\2"), amount);
    }
    fact(w, row++, x, y, T("Disk"), text, ours ? more : NULL);
  }
  if (atapi_drive_count()) fact(w, row++, x, y, T("Drives"), atapi_model(0), NULL);
  if (usb[0]) fact(w, row++, x, y, "USB", usb, NULL);
}

/* ---- the window ---- */

static void render(window_t *w) {
  static const struct { const char *name; uint8_t sign; } list[SECTIONS] = {
      {T("Look"), GEMOS_SIGN_PAINT}, {T("Date and time"), GEMOS_SIGN_CLOCK}, {T("Language"), GEMOS_SIGN_GLOBE},
      {T("This computer"), GEMOS_SIGN_SYSTEM}, {T("About GemOS"), GEMOS_SIGN_GEM}};
  gfx_context_t *ctx = &w->ctx;
  rect_t f = w->frame_rect;
  zones_begin(&zones, w);
  gfx_fill_rect(ctx, f.x, f.y, SIDE, f.h, UI_SIDE);
  gfx_fill_rect(ctx, f.x + SIDE, f.y, f.w - SIDE, f.h, UI_PAPER);
  for (int i = 0; i < SECTIONS; ++i) {
    rect_t r = {f.x + 8, f.y + 12 + i * 31, SIDE - 16, 29};
    bool lit = section == i;
    ui_row(ctx, r, lit ? GEMOS_LOOK_CHOSEN : 0, zones_add(&zones, SECTION + i, r));
    sign_draw(ctx, r.x + 9, r.y + 6, 17, list[i].sign, UI_ACCENT);
    font_label(ctx, (rect_t){r.x + 35, r.y, r.w - 40, r.h}, list[i].name, lit ? UI_STRONG : UI_TEXT, UI_INK, 0);
  }
  int x = f.x + SIDE + 28, y = f.y + 66;
  font_label(ctx, (rect_t){x, f.y + 14, f.w - SIDE - 150, 32}, list[section].name, UI_HEAD, UI_INK, 0);
  switch (section) {
  case LOOK: draw_look(w, x, y); break;
  case CLOCK: draw_clock(w, x, y); break;
  case LANGUAGE:
    for (int i = 0; i < 2; ++i) {
      rect_t r = {x, y + i * 34, 160, 26};
      ui_check(ctx, r, i ? "English" : "Polski",
               GEMOS_LOOK_ROUND | (ui_words_polish() == (i == 0) ? GEMOS_LOOK_CHOSEN : 0),
               zones_add(&zones, SPEAK + i, r));
    }
    font_label(ctx, (rect_t){x, y + 76, 360, 20}, T("It changes at once, in every program."), UI_SMALL, UI_MUTED, 0);
    break;
  case COMPUTER: draw_computer(w, x, y); break;
  default:
    sign_draw(ctx, x, y + 2, 58, GEMOS_SIGN_GEM, UI_ACCENT);
    font_label(ctx, (rect_t){x + 78, y + 6, 240, 24}, "GemOS " GEMOS_VERSION, UI_TITLE, UI_INK, 0);
    font_label(ctx, (rect_t){x + 78, y + 30, 240, 22}, T("MIT licence"), UI_TEXT, UI_MUTED, 0);
    y = system_paragraph(ctx, x, y + 84, f.w - SIDE - 56, 21,
                         T("An operating system written from scratch: loader, kernel, file system, drivers and programs."),
                         UI_TEXT, UI_INK);
    font_label(ctx, (rect_t){x, y + 8, 240, 20}, "gemos.maksu.online", UI_STRONG, UI_ACCENT, 0);
    break;
  }
}

static void handle(window_t *w, event_t *event) {
  (void)w;
  int hit = zones_event(&zones, event);
  if (event->type == EVENT_KEY_PRESS) {
    uint32_t key = event->data.key.character;
    if (key == GEMOS_KEY_UP && section) --section;
    else if (key == GEMOS_KEY_DOWN && section + 1 < SECTIONS) ++section;
    else return;
    note = NULL;
  } else if (!hit) return;
  else if (hit < SECTION + SECTIONS) { section = hit - SECTION; note = NULL; date_touched = false; }
  else if (hit >= STONE && hit < STONE + UI_STONES) ui_choose_stone((unsigned)(hit - STONE));
  else if (hit == LIGHT || hit == LIGHT + 1) ui_choose_dark(hit == LIGHT + 1);
  else if (hit == PLAIN && desktop_has_picture()) (void)disk_work_submit(clear_wallpaper, NULL, 0);
  else if (hit == OTHER) app_open("Photos");
  else if (hit >= WHEEL && hit < WHEEL + 10) turn((hit - WHEEL) / 2, (hit - WHEEL) % 2 ? -1 : 1);
  else if (hit == SET) set_clock();
  else if (hit == SPEAK || hit == SPEAK + 1) ui_choose_polish(hit == SPEAK);
  refresh();
}

static bool bar_control(window_t *w, int x, int y) { (void)w; return zones_bar_control(&zones, x, y); }

static bool changed(void) { return window && section == CLOCK && !date_touched; }

static void open(void) {
  if (!window) {
    note = NULL;
    date_touched = false;
    display[0] = usb[0] = '\0';
    pci_count = 0;
    read_processor();
    (void)pci_walk(look_at, NULL);
    serial_print("[HARDWARE] PCI functions found: ");
    serial_print_dec(pci_count);
    serial_print("\n");
  }
  window_t *w = system_open(&settings, &window, T("Settings"), 608, 440, WINDOW_FLAG_UNIFIED);
  if (w) w->bar_control = bar_control;
}

static void close(window_t *w) { window = NULL; kfree(w); }

static app_t settings = {.name = "Settings", .icon = &icon_settings, .open = open, .render = render,
                         .handle_event = handle, .close = close, .changed = changed};

void settings_register(void) { app_register(&settings); }
