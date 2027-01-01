#include "syscall.h"
#include "gui/topbar/topbar.h"
#include "../drivers/usb.h"
#include "../drivers/atapi.h"
#include "gui/wallpaper.h"

#include "console.h"
#include "app/app_manager.h"
#include "fpu.h"
#include "gdt.h"
#include "idt.h"
#include "include/irq.h"
#include "memory/paging.h"
#include "process.h"
#include "scheduler.h"
#include "../apps/textedit/utextedit_launcher.h"
#include "../apps/paint/paint.h"
#include "../apps/photos/photos.h"

#include "../drivers/pit.h"
#include "../drivers/serial.h"
#include "fs/gemfs.h"
#include "fs/copy_job.h"
#include "fs/usb_files.h"
#include "include/heap.h"
#include "pkg/package.h"
#include "setup/setup.h"
#include "gfx/font/font.h"
#include "include/gui_loop.h"
#include "ui/choices.h"
#include "ui/palette.h"
#include "ui/words.h"
#include "../include/gemos/console_abi.h"
#include <gemos/fs_abi.h>
#include <gemos/memory_abi.h>
#include <gemos/paths.h>
#include <gemos/window_abi.h>
#include <string.h>

#define SYSCALL_DEBUG_WRITE_MAX 256U
#define SYSCALL_CONSOLE_WRITE_CHUNK 128U
/* Longest SYS_file_write: a write keeps the disk until it is done. */

static gemos_console_cell_t console_present_cells[GEMOS_CONSOLE_MAX_CELLS];
/* These syscalls never give up the CPU between the copy and the commit. */
static gemos_draw_command_t window_commands[GEMOS_DRAW_LIMIT];

extern void isr128(void);

static process_t *syscall_current_process(void) {
  return scheduler_get_current_process();
}

int copy_from_user(void *destination, const void *user_source, size_t length) {
  process_t *process = syscall_current_process();

  if (length == 0) {
    return 1;
  }
  if (process == NULL || destination == NULL || user_source == NULL) {
    return 0;
  }
  if (!paging_is_user_range_mapped(process->as.page_directory,
                                   (uintptr_t)user_source, length, 0)) {
    return 0;
  }

  memcpy(destination, user_source, length);
  return 1;
}

int copy_to_user(void *user_destination, const void *source, size_t length) {
  process_t *process = syscall_current_process();

  if (length == 0) {
    return 1;
  }
  if (process == NULL || user_destination == NULL || source == NULL) {
    return 0;
  }
  if (!paging_is_user_range_mapped(process->as.page_directory,
                                   (uintptr_t)user_destination, length, 1)) {
    return 0;
  }

  memcpy(user_destination, source, length);
  return 1;
}

int copy_user_string(char *destination, const char *user_source, size_t max_length) {
  if (destination == NULL || user_source == NULL || max_length == 0) {
    return 0;
  }

  for (size_t i = 0; i < max_length; ++i) {
    char ch;

    if (!copy_from_user(&ch, user_source + i, 1)) {
      return 0;
    }
    destination[i] = ch;
    if (ch == '\0') {
      return 1;
    }
  }

  destination[max_length - 1] = '\0';
  return 1;
}

static uint32_t syscall_debug_write(uintptr_t user_buffer, size_t length) {
  char scratch[SYSCALL_DEBUG_WRITE_MAX + 1];

  if (length > SYSCALL_DEBUG_WRITE_MAX) {
    return (uint32_t)GEMOS_ERR_TOO_BIG;
  }
  if (!copy_from_user(scratch, (const void *)user_buffer, length)) {
    return (uint32_t)GEMOS_ERR_FAULT;
  }

  scratch[length] = '\0';
  serial_print("[USER] ");
  serial_print(scratch);
  return (uint32_t)length;
}

static uint32_t syscall_console_open(uintptr_t user_title, uint32_t cols,
                                     uint32_t rows, uint32_t flags) {
  process_t *process = syscall_current_process();
  char title[GEMOS_CONSOLE_MAX_TITLE + 1];

  if (process == NULL) {
    return (uint32_t)GEMOS_ERR_INVAL;
  }

  title[0] = '\0';
  if (user_title != 0 &&
      !copy_user_string(title, (const char *)user_title, sizeof(title))) {
    return (uint32_t)GEMOS_ERR_FAULT;
  }

  return (uint32_t)console_open(process->pid, title, cols, rows, flags);
}

static uint32_t syscall_console_write(uint32_t handle, uintptr_t user_buffer,
                                      size_t length) {
  process_t *process = syscall_current_process();
  char scratch[SYSCALL_CONSOLE_WRITE_CHUNK];
  size_t offset = 0;
  int total_written = 0;

  if (process == NULL || user_buffer == 0) {
    return (uint32_t)GEMOS_ERR_INVAL;
  }
  if (length == 0) {
    return 0;
  }
  while (offset < length) {
    size_t chunk = length - offset;
    int write_result;

    if (chunk > sizeof(scratch)) {
      chunk = sizeof(scratch);
    }
    if (!copy_from_user(scratch, (const void *)(user_buffer + offset), chunk)) {
      return (uint32_t)GEMOS_ERR_FAULT;
    }

    write_result = console_write(process->pid, (int)handle, scratch, chunk);
    if (write_result < 0) {
      return (uint32_t)write_result;
    }

    total_written += write_result;
    offset += chunk;
  }

  return (uint32_t)total_written;
}

static uint32_t syscall_console_poll_event(uint32_t handle,
                                           uintptr_t user_event_ptr) {
  process_t *process = syscall_current_process();
  gemos_console_event_t event;
  int poll_result;

  if (process == NULL || user_event_ptr == 0) {
    return (uint32_t)GEMOS_ERR_INVAL;
  }

  poll_result = console_poll_event(process->pid, (int)handle, &event);
  if (poll_result <= 0) {
    return (uint32_t)poll_result;
  }
  if (!copy_to_user((void *)user_event_ptr, &event, sizeof(event))) {
    return (uint32_t)GEMOS_ERR_FAULT;
  }

  return 1;
}

/* The two bytes before the return address are "int $0x80" (CD 80). */
static int syscall_can_restart(const registers_t *regs) {
  uint8_t insn[2];

  return regs->eip >= 2U &&
         copy_from_user(insn, (const void *)(uintptr_t)(regs->eip - 2U), 2) &&
         insn[0] == 0xCDU && insn[1] == 0x80U;
}

/*
 * SYS_console_wait_event: console_poll_event that sleeps while the queue is
 * empty. The process blocks with nothing on its kernel stack but the
 * syscall frame, whose EIP is moved back to the int $0x80: when an event
 * (process_wake) or the timeout (scheduler tick) wakes it, the syscall runs
 * again and returns the event, or 0 once the deadline has passed. A killed
 * process therefore never leaves kernel code half way.
 */
static void syscall_console_wait_event(registers_t *regs) {
  process_t *process = syscall_current_process();
  uintptr_t user_event_ptr = (uintptr_t)regs->ecx;
  uint32_t timeout_ms = regs->edx;
  gemos_console_event_t event;
  int poll_result;
  uint64_t now;

  if (process == NULL || user_event_ptr == 0) {
    regs->eax = (uint32_t)GEMOS_ERR_INVAL;
    return;
  }

  poll_result = console_poll_event(process->pid, (int)regs->ebx, &event);
  if (poll_result != 0) {
    process->waiting = 0;
    if (poll_result < 0) {
      regs->eax = (uint32_t)poll_result;
    } else if (!copy_to_user((void *)user_event_ptr, &event, sizeof(event))) {
      regs->eax = (uint32_t)GEMOS_ERR_FAULT;
    } else {
      regs->eax = 1;
    }
    return;
  }

  /* PIT ticks are milliseconds (PIT_FREQ = 1000), like SYS_ticks_ms. */
  now = timer_get_ticks();
  if (!process->waiting) {
    if (timeout_ms == 0) {
      regs->eax = 0;
      return;
    }
    process->waiting = 1;
    process->wait_deadline =
        timeout_ms == GEMOS_WAIT_FOREVER ? 0 : now + timeout_ms;
  } else if (process->wait_deadline != 0 && now >= process->wait_deadline) {
    process->waiting = 0;
    regs->eax = 0;
    return;
  }

  if (!syscall_can_restart(regs)) {
    process->waiting = 0;
    regs->eax = 0;
    return;
  }

  /* EAX still holds SYS_console_wait_event, EBX..EDX the arguments. */
  regs->eip -= 2U;
  scheduler_block_current(process->wait_deadline);
}

static uint32_t syscall_console_clear(uint32_t handle) {
  process_t *process = syscall_current_process();

  if (process == NULL) {
    return (uint32_t)GEMOS_ERR_INVAL;
  }

  return (uint32_t)console_clear(process->pid, (int)handle);
}

static uint32_t syscall_console_present(uint32_t handle,
                                        uintptr_t user_frame_ptr) {
  process_t *process = syscall_current_process();
  gemos_console_frame_t frame;
  size_t cell_count;

  if (process == NULL || user_frame_ptr == 0) {
    return (uint32_t)GEMOS_ERR_INVAL;
  }
  if (!copy_from_user(&frame, (const void *)user_frame_ptr, sizeof(frame))) {
    return (uint32_t)GEMOS_ERR_FAULT;
  }
  if (frame.cols == 0 || frame.rows == 0 ||
      frame.cols > GEMOS_CONSOLE_MAX_COLS || frame.rows > GEMOS_CONSOLE_MAX_ROWS) {
    return (uint32_t)GEMOS_ERR_INVAL;
  }
  if (frame.cursor_row >= frame.rows || frame.cursor_col >= frame.cols) {
    return (uint32_t)GEMOS_ERR_INVAL;
  }

  cell_count = (size_t)frame.cols * (size_t)frame.rows;
  if (cell_count > GEMOS_CONSOLE_MAX_CELLS) {
    return (uint32_t)GEMOS_ERR_INVAL;
  }
  if (frame.cells == NULL) {
    return (uint32_t)GEMOS_ERR_INVAL;
  }

  if (!copy_from_user(console_present_cells, frame.cells,
                      cell_count * sizeof(gemos_console_cell_t))) {
    return (uint32_t)GEMOS_ERR_FAULT;
  }

  return (uint32_t)console_present(process->pid, (int)handle, &frame,
                                   console_present_cells);
}

/* Copy a path from user memory. Unlike copy_user_string, a path that does
 * not fit is an error: cut short, it could name another file. */
static uint32_t copy_user_path(char path[GEMFS_PATH_MAX], uintptr_t user_path) {
  for (size_t i = 0; i < GEMFS_PATH_MAX; ++i) {
    if (!copy_from_user(&path[i], (const char *)user_path + i, 1)) {
      return (uint32_t)GEMOS_ERR_FAULT;
    }
    if (path[i] == '\0') {
      return (uint32_t)GEMOS_OK;
    }
  }
  return (uint32_t)GEMOS_ERR_INVAL;
}

static uint32_t syscall_file_error(int error) {
  switch (error) {
  case GEMFS_ERR_NOFS:
  case GEMFS_ERR_NOENT:
    return (uint32_t)GEMOS_ERR_NOENT;
  case GEMFS_ERR_TOOBIG:
  case GEMFS_ERR_NOSPC:
    return (uint32_t)GEMOS_ERR_TOO_BIG;
  case GEMFS_ERR_SOURCE:
    return (uint32_t)GEMOS_ERR_FAULT;
  case GEMFS_ERR_DENIED:
    return (uint32_t)GEMOS_ERR_DENIED;
  default:
    return (uint32_t)GEMOS_ERR_INVAL;
  }
}

/* GemFS hands the file over block by block, straight into the process.
 * Between blocks other tasks may run, and this process may be killed:
 * then the read stops at the next block. */
static int syscall_user_sink(void *ctx, uint32_t offset, const void *src,
                             uint32_t len) {
  uintptr_t user_buffer = *(const uintptr_t *)ctx;

  if (scheduler_kill_pending()) {
    return -1;
  }
  return copy_to_user((void *)(user_buffer + offset), src, len) ? 0 : -1;
}

/* Reads at most capacity - 1 bytes and ends them with a NUL. Returns the
 * number of bytes read. */
static uint32_t syscall_file_read(uintptr_t user_path, uintptr_t user_buffer,
                                  size_t capacity) {
  char path[GEMFS_PATH_MAX];
  uint8_t terminator = 0;
  uint32_t status;
  int result;

  if (user_path == 0 || user_buffer == 0 || capacity == 0U) {
    return (uint32_t)GEMOS_ERR_INVAL;
  }
  status = copy_user_path(path, user_path);
  if (status != (uint32_t)GEMOS_OK) {
    return status;
  }
  result = gemfs_read_file(path, (uint32_t)(capacity - 1U), syscall_user_sink,
                           &user_buffer);
  if (result < 0) {
    return syscall_file_error(result);
  }
  if (!copy_to_user((void *)(user_buffer + (uint32_t)result), &terminator,
                    1)) {
    return (uint32_t)GEMOS_ERR_FAULT;
  }
  return (uint32_t)result;
}

/* GemFS reads the new contents block by block straight from the process. A
 * process killed in the meantime abandons the write at the next block: the
 * old contents stay. */
static int syscall_user_source(void *ctx, uint32_t offset, void *dst,
                               uint32_t len) {
  uintptr_t user_buffer = *(const uintptr_t *)ctx;

  if (scheduler_kill_pending()) {
    return -1;
  }
  return copy_from_user(dst, (const void *)(user_buffer + offset), len) ? 0
                                                                        : -1;
}

static uint32_t syscall_file_write(uintptr_t user_path,
                                   uintptr_t user_buffer, size_t length) {
  char path[GEMFS_PATH_MAX];
  uint32_t status;
  int result;

  if (user_path == 0 || user_buffer == 0) {
    return (uint32_t)GEMOS_ERR_INVAL;
  }
  if (length > GEMFS_MAX_FILE_SIZE) {
    return (uint32_t)GEMOS_ERR_TOO_BIG;
  }
  status = copy_user_path(path, user_path);
  if (status != (uint32_t)GEMOS_OK) {
    return status;
  }

  /* programs and system files are read-only for processes */
  result = gemfs_write_user(path, (uint32_t)length, syscall_user_source,
                            &user_buffer);
  if (result < 0) {
    return syscall_file_error(result);
  }
  return (uint32_t)result;
}

static uint32_t syscall_file_read_at(uintptr_t user_path, uint32_t offset,
                                     uintptr_t user_buffer, uint32_t length) {
  char path[GEMFS_PATH_MAX];
  uint32_t status;
  int result;

  if (user_path == 0 || (user_buffer == 0 && length != 0U)) {
    return (uint32_t)GEMOS_ERR_INVAL;
  }
  status = copy_user_path(path, user_path);
  if (status != (uint32_t)GEMOS_OK) {
    return status;
  }
  result = gemfs_read_part(path, offset, length, syscall_user_sink,
                           &user_buffer);
  return result < 0 ? syscall_file_error(result) : (uint32_t)result;
}

static uint32_t syscall_file_write_at(uintptr_t user_path, uint32_t offset,
                                      uintptr_t user_buffer, uint32_t length) {
  char path[GEMFS_PATH_MAX];
  uint32_t status;
  int result;

  if (user_path == 0 || (user_buffer == 0 && length != 0U)) {
    return (uint32_t)GEMOS_ERR_INVAL;
  }
  status = copy_user_path(path, user_path);
  if (status != (uint32_t)GEMOS_OK) {
    return status;
  }
  result = gemfs_write_part_user(path, offset, length, syscall_user_source,
                                 &user_buffer);
  return result < 0 ? syscall_file_error(result) : (uint32_t)result;
}

static uint32_t syscall_file_info(uintptr_t user_path, uintptr_t user_info) {
  char path[GEMFS_PATH_MAX];
  gemos_file_info_t info;
  gemfs_stat_t stat;
  uint32_t status;
  int result;

  if (user_path == 0 || user_info == 0) {
    return (uint32_t)GEMOS_ERR_INVAL;
  }
  status = copy_user_path(path, user_path);
  if (status != (uint32_t)GEMOS_OK) {
    return status;
  }
  result = gemfs_stat(path, &stat);
  if (result < 0) {
    return syscall_file_error(result);
  }
  memset(&info, 0, sizeof(info));
  info.type = stat.type == GEMFS_TYPE_DIR ? GEMOS_DIRECTORY : GEMOS_FILE;
  info.size = stat.type == GEMFS_TYPE_DIR ? 0U : stat.size;
  info.flags = (stat.flags & GEMFS_FLAG_SYSTEM) ? GEMOS_FILE_SYSTEM : 0U;
  return copy_to_user((void *)user_info, &info, sizeof(info))
             ? (uint32_t)GEMOS_OK
             : (uint32_t)GEMOS_ERR_FAULT;
}

static bool path_ends_in(const char *path, const char *extension) {
  size_t length = strlen(path);
  size_t tail = strlen(extension);
  if (length < tail) return false;
  path += length - tail;
  while (*extension) {
    char ch = *path++;
    if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
    if (ch != *extension++) return false;
  }
  return true;
}

static int syscall_window_open(const char *title_ptr, uint32_t width,
                               uint32_t height, uint32_t icon) {
  char title[GEMOS_CONSOLE_MAX_TITLE + 1];
  if (!copy_user_string(title, title_ptr, sizeof(title))) {
    return GEMOS_ERR_FAULT;
  }
  return console_open_window(scheduler_get_current_pid(), title, width, height, icon);
}

static int syscall_canvas_open(const char *title_ptr, uint32_t width,
                               uint32_t height, uint32_t flags) {
  char title[GEMOS_CONSOLE_MAX_TITLE + 1];
  if (!copy_user_string(title, title_ptr, sizeof(title))) return GEMOS_ERR_FAULT;
  return console_open_canvas(scheduler_get_current_pid(), title, width, height, flags);
}

static int syscall_canvas_present(int handle, const void *pointer) {
  gemos_canvas_update_t update;
  if (!copy_from_user(&update, pointer, sizeof(update))) return GEMOS_ERR_FAULT;
  return console_present_canvas(scheduler_get_current_pid(), handle, &update);
}

static int syscall_canvas_text(const void *pointer) {
  gemos_canvas_text_t request;
  char text[GEMOS_DRAW_TEXT_BYTES];
  if (!copy_from_user(&request, pointer, sizeof(request))) return GEMOS_ERR_FAULT;
  if (!request.width || request.width > GEMOS_CANVAS_MAX_WIDTH ||
      !request.height || request.height > GEMOS_CANVAS_MAX_HEIGHT ||
      request.stride < request.width || request.stride > GEMOS_CANVAS_MAX_WIDTH ||
      request.x < -2048 || request.x > 2048 || request.y < -2048 || request.y > 2048 ||
      (request.size & 255U) < 10 || (request.size & 255U) > 24 || request.size > 511U ||
      (request.color > 0xffffffU && !ui_is_name(request.color)))
    return GEMOS_ERR_INVAL;
  process_t *process = syscall_current_process();
  size_t span = ((request.height - 1U) * request.stride + request.width) * 4U;
  if (!process || !request.pixels ||
      !paging_is_user_range_mapped(process->as.page_directory,
                                   (uintptr_t)request.pixels, span, 1) ||
      !copy_user_string(text, request.text, sizeof(text))) return GEMOS_ERR_FAULT;

  gfx_context_t ctx;
  gfx_init_context(&ctx, request.pixels, request.width, request.height,
                   request.stride * 4U, 32);
  font_draw_pixels(&ctx, request.x, request.y, text, (int)request.size, request.color);
  return GEMOS_OK;
}

static int syscall_window_present(int handle, const void *commands, uint32_t count) {
  if (count > GEMOS_DRAW_LIMIT) {
    return GEMOS_ERR_TOO_BIG;
  }
  if (!copy_from_user(window_commands, commands, count * sizeof(window_commands[0]))) {
    return GEMOS_ERR_FAULT;
  }
  return console_present_window(scheduler_get_current_pid(), handle, window_commands, count);
}

static int syscall_window_menu(int handle, const void *request, bool actions) {
  gemos_window_menu_t menu;
  if (!copy_from_user(&menu, request, sizeof(menu))) {
    return GEMOS_ERR_FAULT;
  }
  uint32_t owner = scheduler_get_current_pid();
  return actions ? console_window_actions(owner, handle, &menu) :
                   console_window_menu(owner, handle, &menu);
}

static int syscall_window_sheet(int handle, const void *user) {
  static gemos_sheet_t sheet;
  uint32_t owner = scheduler_get_current_pid();
  if (!user) return console_window_sheet(owner, handle, NULL);
  if (!copy_from_user(&sheet, user, sizeof(sheet))) return GEMOS_ERR_FAULT;
  sheet.title[sizeof(sheet.title) - 1] = sheet.text[sizeof(sheet.text) - 1] = '\0';
  sheet.path[sizeof(sheet.path) - 1] = sheet.endings[sizeof(sheet.endings) - 1] = '\0';
  for (unsigned i = 0; i < GEMOS_SHEET_BUTTONS; ++i) sheet.button[i][sizeof(sheet.button[i]) - 1] = '\0';
  return console_window_sheet(owner, handle, &sheet);
}

static int syscall_window_answer(int handle, void *user) {
  const char *path = console_window_answer(scheduler_get_current_pid(), handle);
  if (!path) return GEMOS_ERR_INVAL;
  return copy_to_user(user, path, 128) ? GEMOS_OK : GEMOS_ERR_FAULT;
}

static int syscall_window_title(int handle, const char *user) {
  char title[GEMOS_CONSOLE_MAX_TITLE + 1];
  if (!copy_user_string(title, user, sizeof(title))) return GEMOS_ERR_FAULT;
  return console_window_title(scheduler_get_current_pid(), handle, title);
}

static int syscall_text_fit(const char *user, uint32_t what, uint32_t width, uint32_t *user_used) {
  char text[513];
  uint32_t bytes = what & 0xffffU, size = what >> 16;
  if (bytes > 512U || (size & 255U) < 10 || (size & 255U) > 24 || size > 511U) return GEMOS_ERR_INVAL;
  if (!copy_from_user(text, user, bytes)) return GEMOS_ERR_FAULT;
  text[bytes] = '\0';
  int used = 0;
  int fit = font_text_fit(text, (int)bytes, (int)size, width > 8192U ? 8192 : (int)width, &used);
  uint32_t out = (uint32_t)used;
  return copy_to_user(user_used, &out, sizeof(out)) ? fit : GEMOS_ERR_FAULT;
}

#define CLIPBOARD_MAX (128U * 1024U)
static char *clipboard;
static uint32_t clipboard_length;

static int syscall_clipboard_put(const char *user, uint32_t length) {
  if (length > CLIPBOARD_MAX) return GEMOS_ERR_TOO_BIG;
  char *text = kalloc(length ? length : 1);
  if (!text) return GEMOS_ERR_NOMEM;
  if (!copy_from_user(text, user, length)) { kfree(text); return GEMOS_ERR_FAULT; }
  if (clipboard) kfree(clipboard);
  clipboard = text;
  clipboard_length = length;
  return GEMOS_OK;
}

static int syscall_clipboard_get(char *user, uint32_t capacity) {
  uint32_t length = clipboard_length < capacity ? clipboard_length : capacity;
  if (length && !copy_to_user(user, clipboard, length)) return GEMOS_ERR_FAULT;
  return (int)clipboard_length;
}

static int syscall_text_width(const char *text_ptr, uint32_t size) {
  char text[GEMOS_DRAW_TEXT_BYTES];
  if ((size & 255U) < 10 || (size & 255U) > 24 || size > 511U) {
    return GEMOS_ERR_INVAL;
  }
  if (!copy_user_string(text, text_ptr, sizeof(text))) {
    return GEMOS_ERR_FAULT;
  }
  return font_text_width(text, (int)size);
}

static int directory_error(int error) {
  if (error == GEMFS_ERR_EXIST) return GEMOS_ERR_EXIST;
  if (error == GEMFS_ERR_NOFS) return GEMOS_ERR_NOFS;
  return (int)syscall_file_error(error);
}

typedef struct {
  uint32_t skip;
  gemos_directory_page_t *page;
} directory_read_t;

static void directory_entry(void *ctx, const gemfs_entry_t *entry) {
  directory_read_t *read = ctx;
  if (read->skip) {
    --read->skip;
    return;
  }
  gemos_directory_page_t *page = read->page;
  if (page->count < GEMOS_DIRECTORY_PAGE) {
    gemos_directory_entry_t *out = &page->entries[page->count++];
    out->inode = entry->inode;
    out->type = entry->type;
    strcpy(out->name, entry->name);
  }
}

static int syscall_directory_read(uintptr_t path_ptr, uint32_t first, void *out, bool sized) {
  char path[GEMFS_PATH_MAX];
  int result = (int)copy_user_path(path, path_ptr);
  if (result != GEMOS_OK) return result;

  /* Per-call storage: the process may sleep while GemFS is busy. */
  gemos_sized_directory_page_t page = {0};
  directory_read_t read = {first, &page.page};
  result = gemfs_list_sized(path, directory_entry, &read, &page.page.generation,
                            first, sized ? page.info : NULL);
  if (result < 0) return directory_error(result);
  page.page.total = (uint32_t)result;
  return copy_to_user(out, &page, sized ? sizeof(page) : sizeof(page.page)) ?
         GEMOS_OK : GEMOS_ERR_FAULT;
}

static int syscall_usb_directory(const void *request, uint32_t first,
                                 void *out, uint32_t *dir_out, bool sized) {
  gemos_usb_ref_t ref;
  if (!copy_from_user(&ref, request, sizeof(ref))) return GEMOS_ERR_FAULT;
  gemos_sized_directory_page_t page = {0};
  uint32_t directory;
  int result = usb_files_directory(&ref, first, &page.page, &directory, sized ? page.info : NULL);
  if (result != GEMOS_OK) return result;
  return copy_to_user(out, &page, sized ? sizeof(page) : sizeof(page.page)) &&
         copy_to_user(dir_out, &directory, sizeof(directory)) ? GEMOS_OK : GEMOS_ERR_FAULT;
}

static int syscall_usb_copy(const void *request, uintptr_t path_ptr) {
  gemos_usb_ref_t ref;
  char path[GEMFS_PATH_MAX];
  if (!copy_from_user(&ref, request, sizeof(ref))) return GEMOS_ERR_FAULT;
  int result = (int)copy_user_path(path, path_ptr);
  return result == GEMOS_OK ? usb_files_copy(&ref, path) : result;
}

static int syscall_wallpaper(const void *pointer) {
  gemos_wallpaper_t image;
  char path[GEMFS_PATH_MAX];
  if (!copy_from_user(&image, pointer, sizeof(image))) {
    return GEMOS_ERR_FAULT;
  }
  int result = (int)copy_user_path(path, (uintptr_t)image.path);
  return result == GEMOS_OK ? wallpaper_apply(&image, path) : result;
}

static int syscall_directory_create(uintptr_t path_ptr) {
  char path[GEMFS_PATH_MAX];
  int result = (int)copy_user_path(path, path_ptr);
  if (result != GEMOS_OK) return result;
  result = gemfs_mkdir(path);
  return result == GEMFS_OK ? GEMOS_OK : directory_error(result);
}

/* The Home directory keeps its name and stays */
static bool path_is_home(const char *path) {
  if (strcmp(path[0] == '/' ? path + 1 : path, GEMOS_HOME_PATH + 1) != 0) {
    return false;
  }
  gemfs_stat_t stat;
  return gemfs_stat(path, &stat) == GEMFS_OK && stat.type == GEMFS_TYPE_DIR;
}

static int syscall_entry_delete(uintptr_t path_ptr) {
  char path[GEMFS_PATH_MAX];
  int result = (int)copy_user_path(path, path_ptr);
  if (result != GEMOS_OK) return result;
  if (path_is_home(path)) return GEMOS_ERR_DENIED;
  result = gemfs_delete_user(path);
  return result == GEMFS_OK ? GEMOS_OK : directory_error(result);
}

static int syscall_entry_copy(uintptr_t source_ptr, uintptr_t target_ptr) {
  char source[GEMFS_PATH_MAX];
  char target[GEMFS_PATH_MAX];
  int result = (int)copy_user_path(source, source_ptr);
  if (result != GEMOS_OK) return result;
  result = (int)copy_user_path(target, target_ptr);
  if (result != GEMOS_OK) return result;
  result = gemfs_copy_user(source, target);
  return result == GEMFS_OK ? GEMOS_OK : directory_error(result);
}

static int syscall_copy_start(uintptr_t source_ptr, uintptr_t target_ptr, uint32_t usb) {
  char source[GEMFS_PATH_MAX];
  char target[GEMFS_PATH_MAX];
  gemos_usb_ref_t ref;
  if (usb > 1) return GEMOS_ERR_INVAL;
  int result = (int)copy_user_path(target, target_ptr);
  if (result != GEMOS_OK) return result;
  if (usb) {
    if (!copy_from_user(&ref, (const void *)source_ptr, sizeof(ref))) return GEMOS_ERR_FAULT;
    return copy_job_start(NULL, &ref, target);
  }
  result = (int)copy_user_path(source, source_ptr);
  return result == GEMOS_OK ? copy_job_start(source, NULL, target) : result;
}

static int syscall_copy_poll(void) {
  int result, gemfs_status;
  int progress = copy_job_poll(&result, &gemfs_status);
  if (progress != GEMOS_OK) return progress;
  return result != GEMOS_OK && gemfs_status ? directory_error(result) : result;
}

static int syscall_entry_rename(uintptr_t path_ptr, uintptr_t name_ptr) {
  char path[GEMFS_PATH_MAX];
  char name[GEMFS_PATH_MAX];
  int result = (int)copy_user_path(path, path_ptr);
  if (result != GEMOS_OK) return result;
  result = (int)copy_user_path(name, name_ptr);
  if (result != GEMOS_OK) return result;
  /* As with SYS_file_write, processes neither change programs nor make them. */
  if (path_ends_in(path, ".elf") || path_ends_in(name, ".elf")) {
    return GEMOS_ERR_DENIED;
  }
  if (path_is_home(path)) {
    return GEMOS_ERR_DENIED;
  }
  result = gemfs_rename(path, name);
  return result == GEMFS_OK ? GEMOS_OK : directory_error(result);
}


/* Packages for Version Manager (include/gemos/package_abi.h) */
static int syscall_package_list(uint32_t source, uintptr_t out, uint32_t max) {
  gemos_package_info_t *list;
  int result;

  if (source != GEMOS_PACKAGE_INSTALLED && source != GEMOS_PACKAGE_FLOPPY &&
      source != GEMOS_PACKAGE_CD && source != GEMOS_PACKAGE_USB) {
    return GEMOS_ERR_INVAL;
  }
  if (max > GEMOS_PACKAGE_LIST_MAX) {
    max = GEMOS_PACKAGE_LIST_MAX;
  }
  list = (gemos_package_info_t *)kalloc(sizeof(*list) * GEMOS_PACKAGE_LIST_MAX);
  if (list == NULL) {
    return GEMOS_ERR_TOO_BIG;
  }
  result = source == GEMOS_PACKAGE_INSTALLED
               ? package_list_installed(list, GEMOS_PACKAGE_LIST_MAX)
               : package_list_medium(source, list, GEMOS_PACKAGE_LIST_MAX);
  if (result > 0) {
    uint32_t copy = (uint32_t)result < max ? (uint32_t)result : max;

    if (copy > 0U && !copy_to_user((void *)out, list, sizeof(*list) * copy)) {
      result = GEMOS_ERR_FAULT;
    }
  }
  kfree(list);
  return result;
}

static int syscall_package_install(uintptr_t file_ptr, uint32_t source) {
  char file[GEMOS_PACKAGE_FILE_MAX];

  for (size_t i = 0; i < sizeof(file); ++i) {
    if (!copy_from_user(&file[i], (const char *)file_ptr + i, 1)) {
      return GEMOS_ERR_FAULT;
    }
    if (file[i] == '\0') {
      return package_install(source, file);
    }
  }
  return GEMOS_ERR_INVAL;
}

/* The installer (include/gemos/setup_abi.h) */
static int syscall_disk_list(uintptr_t out, uint32_t max) {
  gemos_disk_info_t disks[GEMOS_DISK_LIST_MAX];
  int count = setup_list_disks(disks, GEMOS_DISK_LIST_MAX);
  uint32_t copy = (uint32_t)count < max ? (uint32_t)count : max;

  if (copy > GEMOS_DISK_LIST_MAX) {
    copy = GEMOS_DISK_LIST_MAX;
  }
  if (copy > 0U && !copy_to_user((void *)out, disks, sizeof(disks[0]) * copy)) {
    return GEMOS_ERR_FAULT;
  }
  return count;
}

static int syscall_memory(uint32_t size, uintptr_t info_ptr) {
  process_t *process = syscall_current_process();
  gemos_memory_t info;
  int result;

  if (process == NULL) {
    return GEMOS_ERR_INVAL;
  }
  result = size == GEMOS_MEMORY_QUERY ? GEMOS_OK
                                      : process_memory_resize(process, size);
  if (info_ptr != 0U) {
    info.base = (uint32_t)process->heap_base;
    info.size = process->heap_size;
    info.limit = (uint32_t)(PAGING_USER_HEAP_LIMIT - process->heap_base);
    info.free_kb = page_frames_free() * (PAGE_SIZE / 1024U);
    info.total_kb = page_frames_total() * (PAGE_SIZE / 1024U);
    if (!copy_to_user((void *)info_ptr, &info, sizeof(info))) {
      return GEMOS_ERR_FAULT;
    }
  }
  return result;
}

int gui_open_path(const char *path) {
  int pid = -1;
  if (path_ends_in(path, ".txt") || path_ends_in(path, ".gemtext")) {
    pid = utextedit_launcher_spawn(path);
  } else if (path_ends_in(path, ".rtf")) {
    const char *program = "/Apps/rich-text/RICHTEXT.ELF";
    gemfs_stat_t info;
    if (gemfs_stat(program, &info) != GEMFS_OK || info.type != GEMFS_TYPE_FILE)
      return GEMOS_ERR_NOENT;
    pid = process_spawn_user_with_arg(program, path);
  } else if (path_ends_in(path, ".png") || path_ends_in(path, ".jpg") || path_ends_in(path, ".jpeg")) {
    pid = photos_launch(path);
  } else if (path_ends_in(path, ".bmp")) {
    pid = paint_launch(path);
  } else if (path_ends_in(path, ".elf")) {
    return process_spawn_user_from_file(path) >= 0 ? GEMOS_OK : GEMOS_ERR_INVAL;
  } else {
    return GEMOS_ERR_INVAL;
  }
  if (pid < 0) return GEMOS_ERR_BUSY;
  shell_note_recent(path);
  return GEMOS_OK;
}

static int syscall_open_path_as(uintptr_t path_ptr, uint32_t action) {
  if (action == GEMOS_OPEN_CD_VERSIONS) {
    if (!atapi_drive_count()) return GEMOS_ERR_NOENT;
    app_open("Version Manager");
    return GEMOS_OK;
  }
  char path[GEMFS_PATH_MAX];
  int result = (int)copy_user_path(path, path_ptr);
  if (result != GEMOS_OK) return result;
  if (!(path_ends_in(path, ".bmp") || path_ends_in(path, ".png") ||
        path_ends_in(path, ".jpg") || path_ends_in(path, ".jpeg"))) return GEMOS_ERR_INVAL;
  if (action == GEMOS_OPEN_PAINT) {
    if (paint_launch(path) < 0) return GEMOS_ERR_BUSY;
    shell_note_recent(path);
    return GEMOS_OK;
  }
  if (action == GEMOS_OPEN_WALLPAPER) return photos_set_wallpaper(path) >= 0 ? GEMOS_OK : GEMOS_ERR_BUSY;
  return GEMOS_ERR_INVAL;
}

static int syscall_open_path(uintptr_t path_ptr) {
  char path[GEMFS_PATH_MAX];
  int result = (int)copy_user_path(path, path_ptr);
  return result == GEMOS_OK ? gui_open_path(path) : result;
}

/*
 * The gate turns interrupts off; a syscall runs with them on, so the clock
 * and the input devices keep working during a long one. An IRQ returns to
 * the syscall (kernel code is never preempted, see kernel/scheduler.c), and
 * state shared with IRQ handlers is changed only inside irq_save(). The
 * way out of the interrupt, where the scheduler may switch tasks, runs with
 * interrupts off again.
 */
void syscall_interrupt_handler(registers_t *regs) {
  irq_enable();
  switch (regs->eax) {
  case SYS_exit:
    /* the task no longer runs: isr_handler switches on the way out */
    scheduler_mark_current_zombie((int32_t)regs->ebx);
    break;
  case SYS_yield:
    regs->eax = 0;
    scheduler_request_yield();
    break;
  case SYS_debug_write:
    regs->eax = syscall_debug_write((uintptr_t)regs->ebx, (size_t)regs->ecx);
    break;
  case SYS_getpid:
    regs->eax = (uint32_t)scheduler_get_current_pid();
    break;
  case SYS_ticks_ms:
    regs->eax = (uint32_t)timer_get_ticks();
    break;
  case SYS_console_open:
    regs->eax = syscall_console_open((uintptr_t)regs->ebx, regs->ecx, regs->edx,
                                     regs->esi);
    break;
  case SYS_console_write:
    regs->eax = syscall_console_write(regs->ebx, (uintptr_t)regs->ecx,
                                      (size_t)regs->edx);
    break;
  case SYS_console_poll_event:
    regs->eax =
        syscall_console_poll_event(regs->ebx, (uintptr_t)regs->ecx);
    break;
  case SYS_console_wait_event:
    syscall_console_wait_event(regs);
    break;
  case SYS_console_clear:
    regs->eax = syscall_console_clear(regs->ebx);
    break;
  case SYS_console_present:
    regs->eax = syscall_console_present(regs->ebx, (uintptr_t)regs->ecx);
    break;
  case SYS_file_read:
    regs->eax = syscall_file_read((uintptr_t)regs->ebx, (uintptr_t)regs->ecx,
                                  (size_t)regs->edx);
    break;
  case SYS_file_write:
    regs->eax = syscall_file_write((uintptr_t)regs->ebx,
                                   (uintptr_t)regs->ecx, (size_t)regs->edx);
    break;
  case SYS_window_open:
    regs->eax = syscall_window_open((const char *)regs->ebx, regs->ecx, regs->edx, regs->esi);
    break;
  case SYS_window_present:
    regs->eax = syscall_window_present((int)regs->ebx, (const void *)regs->ecx, regs->edx);
    break;
  case SYS_window_menu:
  case SYS_window_actions:
    regs->eax = syscall_window_menu((int)regs->ebx, (const void *)regs->ecx,
                                    regs->eax == SYS_window_actions);
    break;
  case SYS_window_sheet:
    regs->eax = (uint32_t)syscall_window_sheet((int)regs->ebx, (const void *)regs->ecx);
    break;
  case SYS_window_answer:
    regs->eax = (uint32_t)syscall_window_answer((int)regs->ebx, (void *)regs->ecx);
    break;
  case SYS_window_title:
    regs->eax = (uint32_t)syscall_window_title((int)regs->ebx, (const char *)regs->ecx);
    break;
  case SYS_text_fit:
    regs->eax = (uint32_t)syscall_text_fit((const char *)regs->ebx, regs->ecx, regs->edx,
                                           (uint32_t *)regs->esi);
    break;
  case SYS_clipboard_put:
    regs->eax = (uint32_t)syscall_clipboard_put((const char *)regs->ebx, regs->ecx);
    break;
  case SYS_clipboard_get:
    regs->eax = (uint32_t)syscall_clipboard_get((char *)regs->ebx, regs->ecx);
    break;
  case SYS_window_pixels:
    regs->eax = (uint32_t)console_window_pixels(scheduler_get_current_pid(), (int)regs->ebx,
                                                regs->ecx, regs->edx);
    break;
  case SYS_text_width:
    regs->eax = syscall_text_width((const char *)regs->ebx, regs->ecx);
    break;
  case SYS_directory_read:
  case SYS_directory_read_sized:
    regs->eax = syscall_directory_read(regs->ebx, regs->ecx, (void *)regs->edx,
                                      regs->eax == SYS_directory_read_sized);
    break;
  case SYS_directory_create:
    regs->eax = syscall_directory_create(regs->ebx);
    break;
  case SYS_entry_rename:
    regs->eax = syscall_entry_rename(regs->ebx, regs->ecx);
    break;
  case SYS_open_path:
    regs->eax = syscall_open_path(regs->ebx);
    break;
  case SYS_fs_generation:
    regs->eax = gemfs_generation();
    break;
  case SYS_entry_delete:
    regs->eax = syscall_entry_delete(regs->ebx);
    break;
  case SYS_entry_copy:
    regs->eax = syscall_entry_copy(regs->ebx, regs->ecx);
    break;
  case SYS_package_list:
    regs->eax = (uint32_t)syscall_package_list(regs->ebx, regs->ecx, regs->edx);
    break;
  case SYS_package_install:
    regs->eax = (uint32_t)syscall_package_install(regs->ebx, regs->ecx);
    break;
  case SYS_disk_list:
    regs->eax = (uint32_t)syscall_disk_list(regs->ebx, regs->ecx);
    break;
  case SYS_install:
    regs->eax = (uint32_t)setup_install(regs->ebx);
    break;
  case SYS_restart:
    if (setup_mode() || !package_wants_restart()) regs->eax = (uint32_t)setup_restart();
    else {
      kernel_request_restart();
      regs->eax = GEMOS_OK;
    }
    break;
  case SYS_color:
    regs->eax = ui_color(regs->ebx);
    break;
  case SYS_language:
    if ((int32_t)regs->ebx >= 0) {
      if (setup_mode()) ui_choose_polish(regs->ebx != 0);
      else { regs->eax = (uint32_t)GEMOS_ERR_DENIED; break; }
    }
    regs->eax = ui_words_polish();
    break;
  case SYS_words: {
    char text[128];
    if (!copy_user_string(text, (const char *)regs->ebx, sizeof(text))) { regs->eax = (uint32_t)GEMOS_ERR_FAULT; break; }
    const char *shown = ui_words(text);
    size_t length = strlen(shown) + 1;
    regs->eax = length > regs->edx ? (uint32_t)GEMOS_ERR_TOO_BIG :
                copy_to_user((void *)regs->ecx, shown, length) ? GEMOS_OK : (uint32_t)GEMOS_ERR_FAULT;
    break;
  }
  case SYS_memory:
    regs->eax = (uint32_t)syscall_memory(regs->ebx, (uintptr_t)regs->ecx);
    break;
  case SYS_file_read_at:
    regs->eax = syscall_file_read_at((uintptr_t)regs->ebx, regs->ecx,
                                     (uintptr_t)regs->edx, regs->esi);
    break;
  case SYS_file_write_at:
    regs->eax = syscall_file_write_at((uintptr_t)regs->ebx, regs->ecx,
                                      (uintptr_t)regs->edx, regs->esi);
    break;
  case SYS_usb_directory:
  case SYS_usb_directory_sized:
    regs->eax = (uint32_t)syscall_usb_directory((const void *)regs->ebx, regs->ecx,
                           (void *)regs->edx, (void *)regs->esi, regs->eax == SYS_usb_directory_sized);
    break;
  case SYS_usb_copy:
    regs->eax = (uint32_t)syscall_usb_copy((const void *)regs->ebx, regs->ecx);
    break;
  case SYS_copy_start:
    regs->eax = syscall_copy_start(regs->ebx, regs->ecx, regs->edx);
    break;
  case SYS_copy_poll:
    regs->eax = syscall_copy_poll();
    break;
  case SYS_copy_cancel:
    regs->eax = copy_job_cancel();
    break;
  case SYS_wallpaper:
    regs->eax = (uint32_t)syscall_wallpaper((const void *)regs->ebx);
    break;
  case SYS_canvas_open:
    regs->eax = (uint32_t)syscall_canvas_open((const char *)regs->ebx, regs->ecx,
                                             regs->edx, regs->esi);
    break;
  case SYS_canvas_present:
    regs->eax = (uint32_t)syscall_canvas_present((int)regs->ebx, (const void *)regs->ecx);
    break;
  case SYS_canvas_text:
    regs->eax = (uint32_t)syscall_canvas_text((const void *)regs->ebx);
    break;
  case SYS_files_media:
    regs->eax = (gemfs_available() ? GEMOS_MEDIA_GEMFS : 0) |
                (usb_port_attached() ? GEMOS_MEDIA_USB : 0) |
                (atapi_drive_count() ? GEMOS_MEDIA_CD : 0);
    break;
  case SYS_open_path_as:
    regs->eax = syscall_open_path_as(regs->ebx, regs->ecx);
    break;
  case SYS_file_info:
    regs->eax = syscall_file_info((uintptr_t)regs->ebx, (uintptr_t)regs->ecx);
    break;
  default:
    regs->eax = (uint32_t)GEMOS_ERR_NOSYS;
    break;
  }
  if (scheduler_kill_pending()) {
    /* killed while it was in here (process_kill_pid): it does not go back
     * to Ring 3 */
    process_t *process = syscall_current_process();

    if (process != NULL && process->state != PROC_ZOMBIE) {
      scheduler_mark_current_zombie(process->exit_code);
    }
  }
  irq_disable();
}

void syscall_init(void) {
  idt_set_gate(SYSCALL_VECTOR, (uint32_t)(uintptr_t)isr128, GDT_KERNEL_CS, 0xEE);
  register_interrupt_handler(SYSCALL_VECTOR, syscall_interrupt_handler);
  serial_print("[SYSCALL] int 0x80 ready\n");
}
