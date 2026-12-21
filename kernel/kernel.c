#include "../drivers/acpi.h"
#include "../drivers/keyboard.h"
#include "../drivers/usb.h"
#include "../drivers/mouse.h"
#include "../drivers/pic.h"
#include "../drivers/pit.h"
#include "../drivers/power.h"
#include "../drivers/serial.h"
#include "../drivers/vbe.h"
#include "../apps/explorer/explorer.h"
#include "../apps/system/system_ui.h"
#include "../apps/versions/versions.h"
#include "pkg/package.h"
#include "setup/setup.h"
#include "ui/textcon.h"
#include "../drivers/ata.h"
#include "boot_log.h"
#include "console.h"
#include "gui/wallpaper.h"
#include "gfx/icons.h"
#include "fpu.h"
#include "gdt.h"
#include "idt.h"
#include "isr.h"
#include "process.h"
#include "scheduler.h"
#include "syscall.h"
#include <io.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "../kernel/app/app_manager.h"
#include "../apps/paint/paint.h"
#include "../apps/photos/photos.h"
#include "../kernel/fs/gemfs.h"
#include "fs/disk_work.h"
#include "../kernel/include/boot_layout.h"
#include "../kernel/font/font_mem.h"
#include "../kernel/gfx/context.h"
#include "../kernel/gfx/font/font.h" // Font Logic
#include "../kernel/gfx/primitives.h"
#include "../kernel/gui/desktop.h"
#include "../kernel/gui/topbar/topbar.h" // Top Bar Integration
#include "../kernel/gui/window/window.h" // WM Integration
#include "../kernel/gui/wm/wm.h"         // WM Integration
#include "../kernel/include/boot_info.h"
#include "../kernel/include/event.h"
#include "../kernel/include/gui_loop.h"
#include "../kernel/include/heap.h"
#include "../kernel/include/irq.h"
#include "../kernel/memory/kstack.h"
#include "../kernel/memory/paging.h"
#include "../kernel/memory/pmm.h"
#ifdef GEMOS_SELFTEST
#include "../kernel/selftest.h"
#endif
#include "../kernel/ui/cursor.h"
#include "../kernel/ui/dock/dock.h"
#include "../kernel/ui/menu.h"
#include "ui/round.h"
#include "../kernel/ui/ui_scale.h"

extern uintptr_t __kernel_end;
/* Heap beyond the backbuffer: glyph caches, windows, kernel stacks of
 * processes (about 0.3 MB in use with three programs open). */
#define HEAP_RESERVE (4 * 1024 * 1024)
#define USERLAND_DEBUG_AUTOSTART 0

/* Copy of the loader's boot info block (kernel/include/boot_info.h) */
boot_info_t boot_info;

/* Global Screen Context */
gfx_context_t screen_ctx;
static bool pending_redraw = true;
/* The mouse moved since the last frame: without a redraw request only the
 * cursor is drawn again (cursor_move_on) */
static bool cursor_moved;

/* Parts of the screen that show something new (kernel_damage), logical
 * pixels; they overlap no other. More than fit: a full frame. */
#define DAMAGE_MAX 16
static rect_t damage[DAMAGE_MAX];
static int damage_count;

/* Frames drawn so far, logged at most every 2 s while there are new ones;
 * tools/smoke.py reads the line */
static uint32_t frames_full;
static uint32_t bands_cancelled, band_max_ms;
static uint32_t frames_partial;
static uint32_t frames_cursor;
static uint32_t full_ms_total;
static uint32_t full_ms_max;
static uint32_t partial_ms_total;
static uint32_t frames_logged;
static uint64_t frames_logged_at;

static void frame_stats_log(uint64_t now) {
  uint32_t frames = frames_full + frames_partial + frames_cursor;

  if (frames == frames_logged || now - frames_logged_at < 2000) {
    return;
  }
  frames_logged = frames;
  frames_logged_at = now;
  serial_print("[GFX] Frames: full=");
  serial_print_dec(frames_full);
  serial_print(" partial=");
  serial_print_dec(frames_partial);
  serial_print(" cursor=");
  serial_print_dec(frames_cursor);
  serial_print(", a full one takes ");
  serial_print_dec(frames_full != 0 ? full_ms_total / frames_full : 0);
  serial_print(" ms on average, ");
  serial_print_dec(full_ms_max);
  serial_print(" ms at most; a partial one ");
  serial_print_dec(frames_partial != 0 ? partial_ms_total / frames_partial : 0);
  serial_print(" ms on average");
  serial_print(", longest band=");
  serial_print_dec(band_max_ms);
  serial_print(" ms, cancelled frames=");
  serial_print_dec(bands_cancelled);
  serial_print("\n");
  band_max_ms = 0;
}

void kernel_request_redraw(void) {
  pending_redraw = true;
  scheduler_wake(TASK_GUI);
}

void kernel_damage(int x, int y, int w, int h) {
  rect_t screen = {0, 0, (int)(screen_ctx.width / ui_scale),
                   (int)(screen_ctx.height / ui_scale)};
  rect_t wanted = {x, y, w, h};
  rect_t r;

  if (!rect_intersect(&wanted, &screen, &r)) {
    return;
  }
  /* a rectangle that meets one already listed takes it in, and may then
   * meet others: keep merging until it meets none */
  for (int i = 0; i < damage_count;) {
    rect_t meet;

    if (!rect_intersect(&r, &damage[i], &meet)) {
      ++i;
      continue;
    }
    int x0 = r.x < damage[i].x ? r.x : damage[i].x;
    int y0 = r.y < damage[i].y ? r.y : damage[i].y;
    int x1 = r.x + r.w > damage[i].x + damage[i].w ? r.x + r.w
                                                    : damage[i].x + damage[i].w;
    int y1 = r.y + r.h > damage[i].y + damage[i].h ? r.y + r.h
                                                    : damage[i].y + damage[i].h;
    r = (rect_t){x0, y0, x1 - x0, y1 - y0};
    damage[i] = damage[--damage_count];
    i = 0;
  }
  if (damage_count == DAMAGE_MAX) {
    pending_redraw = true;
  } else {
    damage[damage_count++] = r;
  }
  scheduler_wake(TASK_GUI);
}

/* The whole scene into screen_ctx (the backbuffer), inside its bound */
static void render_scene(void) {
  desktop_draw(&screen_ctx);
  wm_render_all();
  dock_render(&screen_ctx);
  shell_render(&screen_ctx);
  menu_render(&screen_ctx);
}

/* Set by the GemOS menu's Shutdown, which runs in the GUI task: the loop
 * acts on it after the events it is handling. */
static bool shutdown_requested, restart_requested;

void kernel_request_shutdown(void) { shutdown_requested = true; }
void kernel_request_restart(void) { restart_requested = shutdown_requested = true; }

/* The finished frame from the backbuffer to the screen */
static void present_frame(void *backbuffer, void *vbe_buffer,
                          uint32_t buffer_size, int use_page_flip) {
  (void)buffer_size;
  if (use_page_flip) {
    /* BGA: copy to the invisible back page, then flip atomically */
    vbe_put_screen(vbe_get_back_page(), backbuffer, screen_ctx.pitch);
    vbe_flip();
  } else {
    vbe_put_screen(vbe_buffer, backbuffer, screen_ctx.pitch);
  }
}

/* Draw and copy small horizontal bands. At each boundary the GUI can
 * service input and give other tasks CPU with all scene state consistent.
 * Front-page bands become visible immediately; a full BGA frame can
 * instead complete on its hidden page. No second RAM buffer is needed. */
#define FRAME_BAND_ROWS 32
#define FRAME_WORK_MS 4U

typedef struct {
  rect_t parts[DAMAGE_MAX];
  int count, part, row;
  uint32_t work_ms;
  bool full, hidden;
} frame_work_t;

static void frame_begin(frame_work_t *frame, bool flip) {
  frame->part = 0;
  frame->row = 0;
  frame->work_ms = 0;
  frame->full = pending_redraw;
  frame->hidden = frame->full && flip;
  if (frame->full) {
    frame->parts[0] = (rect_t){0, 0, (int)screen_ctx.width, (int)screen_ctx.height};
    frame->count = 1;
  } else {
    frame->count = damage_count;
    for (int i = 0; i < frame->count; ++i) {
      frame->parts[i] = (rect_t){damage[i].x * ui_scale, damage[i].y * ui_scale,
                                damage[i].w * ui_scale, damage[i].h * ui_scale};
    }
  }
  pending_redraw = false;
  damage_count = 0;
}

static bool frame_active(const frame_work_t *frame) { return frame->part < frame->count; }

#ifdef GEMOS_SELFTEST
static enum { PROBE_IDLE, PROBE_ARMED, PROBE_DRAWING, PROBE_CANCEL, PROBE_DONE } frame_probe;

void kernel_selftest_arm_render(void) {
  frame_probe = PROBE_ARMED;
  scheduler_wake(TASK_GUI);
}

bool kernel_selftest_render_cancelled(void) { return frame_probe == PROBE_DONE; }
#endif

static void frame_step(frame_work_t *frame, uint32_t *front) {
  uint64_t start = timer_get_ticks();
  uint32_t elapsed;
  do {
    rect_t band = frame->parts[frame->part];
    band.y += frame->row;
    band.h -= frame->row;
    if (band.h > FRAME_BAND_ROWS) band.h = FRAME_BAND_ROWS;
    uint64_t band_start = timer_get_ticks();
    uint32_t *target = frame->hidden ? vbe_get_back_page() : front;

    gfx_set_bound(&screen_ctx, &band);
    render_scene();
    gfx_set_bound(&screen_ctx, NULL);
    vbe_put_rect(target, screen_ctx.framebuffer, screen_ctx.pitch,
                 band.x, band.y, band.w, band.h);
    if (!frame->full && (cursor_moved || cursor_overlaps(&band))) {
      cursor_move_on(front);
      cursor_moved = false;
    }

    uint32_t band_ms = (uint32_t)(timer_get_ticks() - band_start);
    if (band_ms > band_max_ms) band_max_ms = band_ms;
    frame->row += band.h;
    if (frame->row == frame->parts[frame->part].h) {
      frame->row = 0;
      ++frame->part;
    }
    elapsed = (uint32_t)(timer_get_ticks() - start);
#ifdef GEMOS_SELFTEST
    if (frame_probe == PROBE_DRAWING && frame_active(frame)) {
      frame_probe = PROBE_CANCEL;
      kernel_request_redraw();
      break;
    }
#endif
  } while (frame_active(frame) && elapsed < FRAME_WORK_MS && !event_pending());
  frame->work_ms += elapsed;

  if (frame_active(frame)) return;
  if (frame->full) {
    cursor_move_on(frame->hidden ? vbe_get_back_page() : front);
    cursor_moved = false;
    if (frame->hidden) vbe_flip();
    ++frames_full;
    if (frames_full == 1) boot_log_finish();
    full_ms_total += frame->work_ms;
    if (frame->work_ms > full_ms_max) full_ms_max = frame->work_ms;
  } else {
    ++frames_partial;
    partial_ms_total += frame->work_ms;
  }
}

/* Shutdown, from the GUI loop. A file system call in progress finishes and
 * no other starts, the screen says it is safe to turn the computer off,
 * and the machine turns off where it can (drivers/power.c). No process
 * runs again: the GUI task keeps the CPU from here on. Text not saved in
 * an editor is lost. */
static void kernel_shutdown(void *backbuffer, void *vbe_buffer,
                            uint32_t buffer_size, int use_page_flip) {
  const char *message = "It is now safe to turn off the computer.";
  int width = (int)(screen_ctx.width / ui_scale);
  int height = (int)(screen_ctx.height / ui_scale);

  serial_print(restart_requested ? "[POWER] Restart requested\n" : "[POWER] Shutdown requested\n");
  gemfs_shutdown();
  if (restart_requested) power_restart();

  screen_ctx.framebuffer = (uint32_t *)backbuffer;
  gfx_reset_clip(&screen_ctx);
  gfx_fill_rect(&screen_ctx, 0, 0, width, height, 0x000000);
  font_draw_text(&screen_ctx, (width - font_text_width(message, 16)) / 2,
                 height / 2 - 10, message, 16, 0xFFFFFF);
  present_frame(backbuffer, vbe_buffer, buffer_size, use_page_flip);
  power_off();
}

/* End of a GUI loop iteration. Kernel code is never preempted, so the GUI
 * task gives up the CPU here and sleeps until an input event, a timer tick,
 * a redraw request or a process exit wakes it (hlt only runs in the idle
 * task). The check and the block happen with interrupts off so that an
 * event pushed in between is not missed. */
static void gui_wait(bool render_pending) {
  uint32_t flags = irq_save();

  if (!render_pending && !event_pending()) {
    scheduler_block_current(0);
  }
  scheduler_yield();
  irq_restore(flags);
}

static void boot_info_log(void) {
  serial_print("[BOOT] Boot drive 0x");
  serial_print_hex(boot_info.boot_drive);
  serial_print(", kernel ");
  serial_print_dec(boot_info.kernel_bytes);
  serial_print(" bytes, VBE mode 0x");
  serial_print_hex(boot_info.vbe_mode);
  serial_print("\n");
  if (boot_info.boot_cd == 2U) {
    serial_print("[BOOT] Started from a CD (no emulation)\n");
  } else if (boot_info.boot_cd == 1U) {
    serial_print("[BOOT] Started from a CD (floppy emulation)\n");
  }
  if (boot_info.loader_revision == 0U) {
    serial_print("[BOOT] Loader from before GemOS 1.1.1\n");
  } else {
    static const char *const a20[] = {"off", "already on", "by the BIOS",
                                      "by the keyboard controller",
                                      "by port 92h"};
    uint32_t method = boot_info.a20_method;

    serial_print("[BOOT] Loader revision ");
    serial_print_dec(boot_info.loader_revision);
    if (boot_info.loader_lba != 0U) {
      serial_print(" from sector ");
      serial_print_dec(boot_info.loader_lba);
    }
    serial_print(", A20 ");
    serial_print(method < sizeof(a20) / sizeof(a20[0]) ? a20[method] : "on");
    serial_print("\n");
  }

  for (uint32_t i = 0; i < boot_info.e820_count; ++i) {
    const e820_entry_t *entry = &boot_info.e820[i];

    serial_print("[BOOT] E820 0x");
    if (entry->base >> 32) {
      serial_print_hex((uint32_t)(entry->base >> 32));
      serial_print(":");
    }
    serial_print_hex((uint32_t)entry->base);
    serial_print(" +0x");
    if (entry->length >> 32) {
      serial_print_hex((uint32_t)(entry->length >> 32));
      serial_print(":");
    }
    serial_print_hex((uint32_t)entry->length);
    serial_print(entry->type == E820_USABLE ? " usable\n" : " reserved\n");
  }
}

/* The loader this kernel was built with (build/boot.bin, build/loader.bin) */
extern uint8_t _binary_boot_bin_start[];
extern uint8_t _binary_loader_bin_start[];

/* On the disk worker: a system package replaces only the kernel, and this
 * is how its loader gets to the disk. */
static void update_loader(const void *unused) {
  int result;

  (void)unused;
  if (!gemfs_boot_verified()) {
    return; /* no GemFS, or a disk that needs tools/mkgemfs check first */
  }
  result = gemfs_update_boot_loader(_binary_boot_bin_start,
                                    _binary_loader_bin_start,
                                    boot_info.loader_lba);
  if (result > 0) {
    serial_print("[BOOT] New loader in sector ");
    serial_print_dec((uint32_t)result);
    serial_print(", used from the next start\n");
  } else if (result < 0) {
    serial_print("[BOOT] Loader not updated: ");
    serial_print(gemfs_error(result));
    serial_print("\n");
  }
}

void kernel_main(const boot_info_t *loader_info) {
  /* Initialize Serial Port for debugging */
  serial_init();
  serial_print("\n[BOOT] GemOS Kernel Starting...\n");
  {
    char version[KERNEL_VERSION_MAX + 1];

    memcpy(version, gemos_kernel_version, KERNEL_VERSION_MAX);
    version[KERNEL_VERSION_MAX] = '\0';
    serial_print("[BOOT] GemOS ");
    serial_print(version);
    serial_print("\n");
  }

  /* The block lives in stage 2's memory: copy it before anything else. */
  if (loader_info == NULL || loader_info->magic != BOOT_INFO_MAGIC ||
      loader_info->e820_count > BOOT_INFO_E820_MAX) {
    serial_print("[PANIC] No valid boot info from the loader\n");
    for (;;)
      __asm__ volatile("cli; hlt");
  }
  memcpy(&boot_info, loader_info, sizeof(boot_info));
  textcon_init(); /* the log on the screen too, until the desktop */
  boot_info_log();

  gdt_init();

  /* Initialize Interrupt Service Routines */
  init_isr();

  /* FPU before any floating point code and before the scheduler, which
   * gives every task its own FPU state */
  fpu_init();
  serial_print("[BOOT] ISR initialized\n");

  /* Initialize PIC */
  init_pic();
  serial_print("[BOOT] PIC initialized (0x20/0x28)\n");

  /* Initialize System Timer (PIT) */
  init_pit();

  /* Heap and page frames from the E820 map; the heap must hold the
   * backbuffer of the video mode the loader set. */
  const vbe_mode_info_t *mode = (const vbe_mode_info_t *)boot_info.vbe_mode_info;
  memory_layout_t memory;
  if (!pmm_plan((uintptr_t)&__kernel_end,
                (size_t)mode->pitch * mode->height + HEAP_RESERVE, &memory)) {
    serial_print("[PANIC] System halted: not enough memory\n");
    for (;;)
      __asm__ volatile("cli; hlt");
  }
  acpi_init();
  heap_init(memory.heap_start, memory.heap_size);

  /* Initialize Event System */
  event_init();

  /* File system. Started from the install floppy (setup mode), GemOS
   * mounts no disk: GemOS Setup may then erase any of them. */
  if (setup_mode()) {
    ata_init();
    serial_print("[GemFS] Setup mode: no disk mounted\n");
  } else {
    gemfs_init();
  }

  /* Print VBE info */
  vbe_mode_info_t *vbe_info = (vbe_mode_info_t *)boot_info.vbe_mode_info;

  serial_print("[BOOT] VBE Mode Info:\n");
  serial_print("  Resolution: ");
  serial_print_dec(vbe_info->width);
  serial_print("x");
  serial_print_dec(vbe_info->height);
  serial_print("x");
  serial_print_dec(vbe_info->bpp);
  serial_print("\n");
  serial_print("  Framebuffer: 0x");
  serial_print_hex(vbe_info->physbase);
  serial_print("\n");

  /* Initialize VBE Driver */
  vbe_init(vbe_info->physbase, vbe_info->width, vbe_info->height, vbe_info->bpp,
           vbe_info->pitch);

  /* The loader falls back to smaller modes (boot/stage2/loader.asm): the UI
   * is drawn 2x on Full HD and 1x below, so it keeps at least 800x540
   * logical pixels. */
  ui_scale = (vbe_info->width >= 1920 && vbe_info->height >= 1080) ? 2 : 1;

  /* Enable kernel-owned paging and a dedicated 4 KB frame pool. */
  paging_init(memory.frames_start, memory.frames_end);
  paging_self_test();

  /* Guard pages below the kernel stacks; a double fault (e.g. a stack
   * running into its guard) switches to its own task and stack. */
  kstack_init();
  gdt_init_double_fault((uint32_t)(uintptr_t)paging_get_directory(),
                        (uint32_t)kstack_double_fault_top(),
                        isr_double_fault_task);
  idt_set_gate(8, 0, GDT_DOUBLE_FAULT_TSS_SEL, 0x85); /* task gate */
  /* USB: its controller's registers go into the kernel's page tables
   * before process_init, which copies them into every process */
  usb_init();

  /* Keyboard and mouse after USB: a BIOS that emulates a PS/2 keyboard on
   * the USB controller stands between the kernel and ports 60h and 64h
   * until the controller is taken from it. */
  init_keyboard();
  init_mouse();
  process_init();

  /* Initialize Graphics Context */
  /* DOUBLE BUFFERING SETUP */
  uint32_t screen_width = vbe_get_width();
  uint32_t screen_height = vbe_get_height();
  /* The backbuffer is always 32 bits a pixel; drivers/vbe.c converts it
   * for a 24- or 16-bit screen on the way out. */
  uint32_t screen_pitch = screen_width * 4U;
  uint32_t buffer_size = screen_height * screen_pitch;

  /* Allocate Backbuffer (needed for rendering even with page flip) */
  void *backbuffer = kalloc(buffer_size);
  if (!backbuffer) {
    serial_print("[PANIC] Failed to allocate backbuffer!\n");
    for (;;)
      __asm__("hlt");
  }

  serial_print("[GFX] Backbuffer allocated at 0x");
  serial_print_hex((uintptr_t)backbuffer);
  serial_print(" Size: ");
  serial_print_dec(buffer_size);
  serial_print("\n");

  /* Store VBE framebuffer for fallback memcpy blit */
  void *vbe_buffer = (void *)vbe_get_framebuffer();

  /* Check BGA page flip support */
  int use_page_flip = vbe_has_page_flip();
  if (use_page_flip) {
    serial_print("[GFX] BGA page flipping enabled (tear-free)\n");
  } else {
    serial_print("[GFX] BGA page flip unavailable, using memcpy blit\n");
  }

  /* Initialize Context with BACKBUFFER */
  gfx_init_context(&screen_ctx, (uint32_t *)backbuffer, screen_width,
                   screen_height, screen_pitch, 32);

  desktop_prepare(screen_width, screen_height);

  /* Initialize Scheduler (overrides IDT gate 32 with scheduler_irq0_stub).
   * Must be called before STI (so the new IRQ0 handler is in place when
   * interrupts fire). */
  scheduler_init();
  disk_work_init();
  syscall_init();

  /* Enable Interrupts */
  serial_print("[BOOT] Enabling Interrupts (STI)...\n");
  __asm__ volatile("sti");

  /* Load Font */
  extern uint8_t _binary_font_ttf_start[];
  extern uint8_t _binary_font_ttf_end[];
  size_t font_size = (size_t)(_binary_font_ttf_end - _binary_font_ttf_start);

  serial_print("[BOOT] Loading Font System...\n");
  font_mem_init();
  font_load_ttf(_binary_font_ttf_start, font_size);

  serial_print("\n[BOOT] Kernel initialization complete\n");
  serial_print("[BOOT] Entering main loop (UX-FIX-1 Mode)...\n");

  /* Initialize Cursor */
  cursor_init(&screen_ctx);

  /* Initialize Subsystems */
  wm_init(&screen_ctx);
  ui_round_init();
  icons_init();
  shell_init();
  dock_init();
  app_manager_init();
  console_init();

  extern void testapp_register(void);
  testapp_register();

  extern void uabout_launcher_register(void);
  uabout_launcher_register();

  extern void terminal_register(void);
  terminal_register();

  extern void uterm_launcher_register(void);
  uterm_launcher_register();

  extern void utextedit_launcher_register(void);
  utextedit_launcher_register();

  explorer_init();
  versions_init();
  paint_init();
  photos_init();
  date_time_register();
  task_manager_register();
  hardware_info_register();
  wallpaper_settings_register();

  serial_print("[BOOT] Window Manager Active\n");

#if USERLAND_DEBUG_AUTOSTART
  if (process_seed_userland()) {
    process_spawn_user_from_file("USRSMOKE.ELF");
  }
#else
  process_seed_userland();
#endif
  if (!setup_mode()) {
    (void)disk_work_submit(update_loader, NULL, 0);
  }
  package_init(); /* installed apps into the Apps menu */
  wallpaper_restore();
  setup_init();   /* setup mode: GemOS Setup opens */

#ifdef GEMOS_SELFTEST
  selftest_start();
#endif

  /* The desktop's first frame replaces the boot log on the screen; only a
   * panic brings it back */
  textcon_stop();

  /* Main kernel loop */
  event_t ev;
  uint64_t last_render_tick = 0;
  uint64_t clock_checked_at = 0;
  frame_work_t frame = {0};

  /* Target FPS: 60 -> ~16.6ms per frame */
  /* PIT is 1000Hz, so 16 ticks */
  const uint64_t TICKS_PER_FRAME = 16;

  for (;;) {
    process_reap_zombies();

    /* Process Events */
    while (event_pop(&ev)) {
      if (ev.type == EVENT_MOUSE_MOVE) {
        /* A move only draws the cursor again, unless it changes the scene:
         * the open menu lights up the item under the pointer, and the
         * window manager (a window dragged) and the apps (hover) ask for a
         * frame themselves. */
        bool over_menu = false;

        if (wm_grabs_pointer()) {
          wm_handle_event(&ev); /* a window dragged or resized, also over the dock */
        } else if (shell_event(&ev) || menu_handle_event(&ev) || dock_handle_event(&ev)) {
          over_menu = true;
        } else {
          wm_handle_event(&ev);
        }
        /* over a window edge the cursor shows which way it resizes */
        wm_update_hover(over_menu ? -1 : ev.data.mouse.x, over_menu ? -1 : ev.data.mouse.y);
        cursor_set_shape(over_menu ? CURSOR_ARROW
                                   : wm_pointer_shape(ev.data.mouse.x,
                                                      ev.data.mouse.y));
        cursor_moved = true;
      } else if (ev.type == EVENT_MOUSE_CLICK ||
                 ev.type == EVENT_MOUSE_RELEASE) {
        if (ev.data.mouse.button != MOUSE_BUTTON_LEFT) {
          if (ev.type == EVENT_MOUSE_CLICK &&
              ev.data.mouse.button == MOUSE_BUTTON_RIGHT &&
              !(ev.data.mouse.buttons & MOUSE_BUTTON_LEFT)) {
            menu_hide();
            if (!shell_event(&ev)) wm_handle_event(&ev);
          }
          continue;
        }
        if (menu_is_context_active()) {
          menu_handle_event(&ev);
          continue;
        }
        /* A release ends a window drag wherever it happens, also over
         * the topbar or the dock, which take the event below. */
        if (ev.type == EVENT_MOUSE_RELEASE) {
          wm_handle_event(&ev);
        }

        /* Topbar clicks can switch an open menu in one action. What a
         * click changes reports its own rectangles: the window stack
         * (wm.c), the dock, the topbar, menus and the apps. */
        if (!shell_event(&ev) && !menu_handle_event(&ev) &&
            !dock_handle_event(&ev) && ev.type == EVENT_MOUSE_CLICK) {
          wm_handle_event(&ev);
        }
      } else if (ev.type == EVENT_KEY_PRESS) {
        /* Compositor diagnostics: reproduce a complete repaint without
         * changing focus, z-order or any app state (Ctrl+Alt+F12). */
        if (ev.data.key.key_code == 0x58 &&
            (ev.data.key.modifiers & (GEMOS_KEYMOD_CTRL | GEMOS_KEYMOD_ALT)) ==
                (GEMOS_KEYMOD_CTRL | GEMOS_KEYMOD_ALT)) {
          kernel_request_redraw();
          continue;
        }
        if (!shell_event(&ev) && !menu_handle_event(&ev) && !dock_handle_event(&ev))
          wm_handle_event(&ev);
      } else if (ev.type == EVENT_KEY_RELEASE) {
        if (!shell_event(&ev)) wm_handle_event(&ev);
      } else if (ev.type == EVENT_REDRAW_REQUEST) {
        pending_redraw = true;
      }
      /* EVENT_TIMER_TICK only wakes the loop for the frame pacing below. */
    }

    if (shutdown_requested) {
      kernel_shutdown(backbuffer, vbe_buffer, buffer_size, use_page_flip);
    }

    /* The clock in the topbar and what some apps show (the Log Viewer's
     * log) change without an event: they are read only while a frame
     * draws them */
    uint64_t now = timer_get_ticks();
    if (now - clock_checked_at >= 1000) {
      clock_checked_at = now;
      shell_tick();
      app_manager_damage_changed();
    }

    uint32_t *front = use_page_flip ? vbe_get_front_page() : vbe_buffer;
#ifdef GEMOS_SELFTEST
    if (frame_probe == PROBE_ARMED && !frame_active(&frame) && !pending_redraw) {
      frame_probe = PROBE_DRAWING;
      kernel_damage(0, 0, (int)(screen_width / ui_scale), (int)(screen_height / ui_scale));
    }
#endif
    if (frame_active(&frame) && ((!frame.full && pending_redraw) ||
                                (frame.hidden && (pending_redraw || damage_count)))) {
      /* A new full draw supersedes old bands. Invalidate a hidden frame
       * when its snapshot changed, then repaint the live page so ongoing
       * input cannot continuously restart the hidden frame. */
      if (frame.hidden) pending_redraw = true;
      frame_begin(&frame, false);
      ++bands_cancelled;
#ifdef GEMOS_SELFTEST
      if (frame_probe == PROBE_CANCEL) frame_probe = PROBE_DONE;
#endif
    } else if (!frame_active(&frame) &&
               now - last_render_tick >= TICKS_PER_FRAME) {
      last_render_tick = now;
      if (pending_redraw || damage_count) {
        frame_begin(&frame, use_page_flip);
      } else if (cursor_moved) {
        cursor_move_on(front);
        cursor_moved = false;
        ++frames_cursor;
      }
    }
    if (frame_active(&frame)) {
      frame_step(&frame, front);
    }
    frame_stats_log(now);

#ifdef GEMOS_SELFTEST
    selftest_gui_iteration();
#endif
    gui_wait(frame_active(&frame));
  }
}
