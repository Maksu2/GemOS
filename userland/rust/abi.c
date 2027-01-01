#include <gemos/user_api.h>
#include <gemos/canvas.h>
#include <gemos/fs_abi.h>
#include <gemos/package_abi.h>
#include <gemos/setup_abi.h>
#include <gemos/paths.h>
#include <gemos/window_abi.h>
#include <gemos/usb_files_abi.h>
#include <string.h>

/* The Rust event shape is used as the destination of a kernel copy. */
_Static_assert(sizeof(gemos_console_event_t) == 16 &&
               __builtin_offsetof(gemos_console_event_t, type) == 0 &&
               __builtin_offsetof(gemos_console_event_t, key_code) == 4 &&
               __builtin_offsetof(gemos_console_event_t, character) == 8 &&
               __builtin_offsetof(gemos_console_event_t, modifiers) == 12,
               "Update the Rust console event layout");
_Static_assert(GEMOS_CONSOLE_EVENT_KEY == 1 &&
               GEMOS_CONSOLE_EVENT_CLOSE_REQUEST == 2 &&
               GEMOS_WAIT_FOREVER == 0xFFFFFFFFU && GEMOS_ERR_INVAL == -1,
               "Update the Rust ABI constants");

_Static_assert(sizeof(gemos_surface_t) == 16 && sizeof(gemos_point_t) == 8 &&
                   sizeof(gemos_canvas_rect_t) == 16 && GEMOS_CANVAS_KEY_UP == 10 &&
                   GEMOS_CANVAS_MAX_WIDTH == 1024 && GEMOS_CANVAS_MAX_HEIGHT == 768 &&
                   GEMOS_ICON_PAINT == 13 && GEMOS_CANVAS_FIXED_WINDOW == 0x80000000U,
               "Update the Rust canvas ABI");

int32_t gemos_rust_canvas_open(const char *title, uint32_t width,
                               uint32_t height, uint32_t flags) {
  return gemos_canvas_open(title, width, height, flags);
}

uint32_t gemos_rust_ticks_ms(void) { return (uint32_t)gemos_ticks_ms(); }

const uint32_t gemos_rust_key_escape = GEMOS_KEY_ESC;

/* The Rust SDK uses the same syscall numbers and calling convention as C apps. */
int32_t gemos_rust_console_open(const char *title, uint32_t cols,
                                uint32_t rows) {
  return gemos_console_open(title, cols, rows, 0);
}

int32_t gemos_rust_console_write(int32_t handle, const char *bytes,
                                 size_t length) {
  return gemos_console_write(handle, bytes, length);
}

int32_t gemos_rust_console_wait_event(int32_t handle,
                                      gemos_console_event_t *event,
                                      uint32_t timeout_ms) {
  return gemos_console_wait_event(handle, event, timeout_ms);
}

int32_t gemos_rust_file_read(const char *path, char *buffer, size_t capacity) {
  return gemos_file_read(path, buffer, capacity);
}

int32_t gemos_rust_file_write(const char *path, const char *bytes,
                              size_t length) {
  return gemos_file_write(path, bytes, length);
}

int32_t gemos_rust_debug_write(const char *bytes, size_t length) {
  return gemos_debug_write(bytes, length);
}

_Noreturn void gemos_rust_exit(int32_t status) {
  gemos_exit(status);
}

/* The prebuilt alloc crate is compiled for unwinding and names the
 * personality routine in its unwind tables. GemOS programs are built with
 * panic=abort: nothing unwinds, so nothing ever calls it. */
void rust_eh_personality(void) {}

int32_t gemos_rust_memory(uint32_t size, gemos_memory_t *info) {
  return gemos_memory(size, info);
}

/* The Rust Info struct in userland/rust/memory.rs is this one. */
_Static_assert(sizeof(gemos_memory_t) == 20 &&
                   __builtin_offsetof(gemos_memory_t, total_kb) == 16,
               "Update the Rust memory Info layout");

/* A single table supplies the mapped key codes to the Rust window SDK. */
const uint8_t gemos_rust_window_keys[] = {
    GEMOS_KEY_BACKSPACE, GEMOS_KEY_ENTER, GEMOS_KEY_ESC, GEMOS_KEY_UP,
    GEMOS_KEY_DOWN, GEMOS_KEY_LEFT, GEMOS_KEY_RIGHT, GEMOS_KEY_HOME,
    GEMOS_KEY_END, GEMOS_KEY_PAGE_UP, GEMOS_KEY_PAGE_DOWN, GEMOS_KEY_F2,
    GEMOS_KEY_DELETE,
};

_Static_assert(GEMOS_KEYMOD_CTRL == 1 && GEMOS_KEYMOD_ALT == 4,
               "Update the Rust key modifiers");
_Static_assert(GEMOS_WINDOW_LEFT_PRESS == 3 && GEMOS_WINDOW_RIGHT_PRESS == 4 &&
                   GEMOS_WINDOW_POINTER_MOVE == 5 && GEMOS_WINDOW_LEFT_RELEASE == 6 &&
                   GEMOS_WINDOW_RESIZE == 7 && GEMOS_WINDOW_MENU_ACTION == 8 &&
                   GEMOS_WINDOW_FS_CHANGED == 9,
               "Update the Rust window events");
_Static_assert(GEMOS_DRAW_LIMIT == 192 && sizeof(gemos_draw_command_t) == 156 &&
                   GEMOS_DRAW_FILL == 1 && GEMOS_DRAW_FRAME == 2 &&
                   GEMOS_DRAW_TEXT == 3 && GEMOS_DRAW_ICON == 4,
               "Update the Rust draw commands");
_Static_assert(GEMOS_ICON_FOLDER == 1 && GEMOS_ICON_TEXT == 2 &&
                   GEMOS_ICON_PROGRAM == 3 && GEMOS_ICON_FILE == 4 &&
                   GEMOS_ICON_PACKAGE == 5 && GEMOS_ICON_FLOPPY == 6 &&
                   GEMOS_ICON_SYSTEM == 7 && GEMOS_ICON_VERSIONS == 8 &&
                   GEMOS_ICON_SETUP == 9 && GEMOS_ICON_DISK == 10,
               "Update the Rust icon IDs");
_Static_assert(GEMOS_MENU_LIMIT == 8 && sizeof(gemos_menu_item_t) == 36 &&
                   sizeof(gemos_window_menu_t) == 300,
               "Update the Rust menu ABI");
_Static_assert(GEMOS_DIRECTORY_PAGE == 48 && sizeof(gemos_directory_entry_t) == 64 &&
                   sizeof(gemos_directory_page_t) == 3084 &&
                   GEMOS_NAME_BYTES == 56 && GEMOS_PATH_BYTES == 128,
               "Update the Rust directory ABI");
_Static_assert(GEMOS_DIRECTORY == 2 && GEMOS_ERR_TOO_BIG == -4 &&
                   GEMOS_ERR_EXIST == -8 && GEMOS_ERR_NOFS == -9,
               "Update the Rust file constants");

int32_t gemos_rust_window_open(const char *title, uint32_t width, uint32_t height,
                               uint32_t icon) {
  return gemos_syscall4(SYS_window_open, (uintptr_t)title, width, height, icon);
}

uint32_t gemos_rust_color(uint32_t name) { return (uint32_t)gemos_syscall1(SYS_color, name); }
int32_t gemos_rust_clipboard_put(const char *text, uint32_t length) {
  return gemos_syscall2(SYS_clipboard_put, (uintptr_t)text, length);
}
int32_t gemos_rust_clipboard_get(char *text, uint32_t capacity) {
  return gemos_syscall2(SYS_clipboard_get, (uintptr_t)text, capacity);
}
int32_t gemos_rust_window_actions(int32_t handle, const void *menu) {
  return gemos_syscall2(SYS_window_actions, (uintptr_t)handle, (uintptr_t)menu);
}
int32_t gemos_rust_language(int32_t polish) { return gemos_syscall1(SYS_language, (uintptr_t)polish); }

int32_t gemos_rust_window_sheet(int32_t handle, const void *sheet) {
  return gemos_syscall2(SYS_window_sheet, (uintptr_t)handle, (uintptr_t)sheet);
}

int32_t gemos_rust_window_answer(int32_t handle, char *path) {
  return gemos_syscall2(SYS_window_answer, (uintptr_t)handle, (uintptr_t)path);
}

int32_t gemos_rust_window_title(int32_t handle, const char *title) {
  return gemos_syscall2(SYS_window_title, (uintptr_t)handle, (uintptr_t)title);
}

int32_t gemos_rust_window_pixels(int32_t handle, uint32_t width, uint32_t height) {
  return gemos_syscall3(SYS_window_pixels, (uintptr_t)handle, width, height);
}

int32_t gemos_rust_canvas_part(int32_t handle, const uint32_t *pixels, uint32_t stride,
                               int32_t x, int32_t y, int32_t w, int32_t h) {
  gemos_canvas_update_t update = {pixels + y * (int32_t)stride + x, stride, {x, y, w, h}};
  return gemos_canvas_submit(handle, &update);
}

int32_t gemos_rust_window_present(int32_t handle, const gemos_draw_command_t *commands,
                                  uint32_t count) {
  return gemos_syscall3(SYS_window_present, (uintptr_t)handle, (uintptr_t)commands, count);
}

int32_t gemos_rust_window_menu(int32_t handle, const gemos_window_menu_t *menu) {
  return gemos_syscall2(SYS_window_menu, (uintptr_t)handle, (uintptr_t)menu);
}

int32_t gemos_rust_text_width(const char *text, uint32_t size) {
  return gemos_syscall2(SYS_text_width, (uintptr_t)text, size);
}

int32_t gemos_rust_directory_read(const char *path, uint32_t first,
                                  gemos_sized_directory_page_t *page) {
  return gemos_syscall3(SYS_directory_read_sized, (uintptr_t)path, first, (uintptr_t)page);
}

int32_t gemos_rust_directory_create(const char *path) {
  return gemos_syscall1(SYS_directory_create, (uintptr_t)path);
}

int32_t gemos_rust_entry_rename(const char *path, const char *name) {
  return gemos_syscall2(SYS_entry_rename, (uintptr_t)path, (uintptr_t)name);
}

int32_t gemos_rust_entry_delete(const char *path) {
  return gemos_syscall1(SYS_entry_delete, (uintptr_t)path);
}

int32_t gemos_rust_entry_copy(const char *source, const char *target) {
  return gemos_syscall2(SYS_entry_copy, (uintptr_t)source, (uintptr_t)target);
}

int32_t gemos_rust_open_path(const char *path) {
  return gemos_syscall1(SYS_open_path, (uintptr_t)path);
}

uint32_t gemos_rust_fs_generation(void) {
  return (uint32_t)gemos_syscall0(SYS_fs_generation);
}

_Static_assert(sizeof(gemos_package_info_t) == 92 &&
                   __builtin_offsetof(gemos_package_info_t, file) == 72 &&
                   __builtin_offsetof(gemos_package_info_t, kind) == 85 &&
                   __builtin_offsetof(gemos_package_info_t, size) == 88 &&
                   GEMOS_PACKAGE_LIST_MAX == 32 && GEMOS_PACKAGE_SYSTEM == 1 &&
                   GEMOS_PACKAGE_APP == 2 && GEMOS_ERR_DENIED == -7 &&
                   GEMOS_ERR_NO_DISK == -10 && GEMOS_ERR_IO == -11 &&
                   GEMOS_ERR_FORMAT == -12,
               "Update the Rust package ABI");

int32_t gemos_rust_package_list(uint32_t source, gemos_package_info_t *out,
                                uint32_t max) {
  return gemos_syscall3(SYS_package_list, source, (uintptr_t)out, max);
}

int32_t gemos_rust_package_install(const char *file, uint32_t source) {
  return gemos_syscall2(SYS_package_install, (uintptr_t)file, source);
}

_Static_assert(sizeof(gemos_disk_info_t) == 56 && GEMOS_DISK_LIST_MAX == 4 &&
                   GEMOS_DISK_MIN_SECTORS == 32768U && GEMOS_DISK_EMPTY == 0 &&
                   GEMOS_DISK_GEMOS == 1 && GEMOS_DISK_GEMFS == 2 &&
                   GEMOS_DISK_OTHER == 3,
               "Update the Rust setup ABI");

int32_t gemos_rust_disk_list(gemos_disk_info_t *out, uint32_t max) {
  return gemos_syscall2(SYS_disk_list, (uintptr_t)out, max);
}

int32_t gemos_rust_install(uint32_t index) {
  return gemos_syscall1(SYS_install, index);
}

int32_t gemos_rust_restart(void) {
  return gemos_syscall0(SYS_restart);
}

const char *gemos_rust_home(void) {
  return GEMOS_HOME_PATH;
}

/* LLVM can lower byte-slice equality to bcmp on the freestanding target. */
int bcmp(const void *left, const void *right, size_t length) {
  return memcmp(left, right, length);
}

int32_t gemos_rust_usb_directory(const gemos_usb_ref_t *ref, uint32_t first,
                                 gemos_sized_directory_page_t *page, uint32_t *directory) {
  return gemos_syscall4(SYS_usb_directory_sized, (uintptr_t)ref, first, (uintptr_t)page,
                        (uintptr_t)directory);
}

int32_t gemos_rust_copy_start(const void *source, const char *target, uint32_t usb) {
  return gemos_syscall3(SYS_copy_start, (uintptr_t)source, (uintptr_t)target, usb);
}

int32_t gemos_rust_copy_poll(void) { return gemos_syscall0(SYS_copy_poll); }

int32_t gemos_rust_copy_cancel(void) { return gemos_syscall0(SYS_copy_cancel); }

int32_t gemos_rust_usb_copy(const gemos_usb_ref_t *ref, const char *target) {
  return gemos_syscall2(SYS_usb_copy, (uintptr_t)ref, (uintptr_t)target);
}

int32_t gemos_rust_open_as(const char *path, uint32_t action) {
  return gemos_syscall2(SYS_open_path_as, (uintptr_t)path, action);
}

uint32_t gemos_rust_files_media(void) {
  return gemos_syscall0(SYS_files_media);
}
