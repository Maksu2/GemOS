#ifndef GEMOS_SYSCALL_ABI_H
#define GEMOS_SYSCALL_ABI_H

#define GEMOS_SYSCALL_VECTOR 0x80U

enum {
  SYS_exit = 0,
  SYS_yield = 1,
  SYS_debug_write = 2,
  SYS_getpid = 3,
  SYS_ticks_ms = 4,
  SYS_console_open = 5,
  SYS_console_write = 6,
  SYS_console_poll_event = 7,
  SYS_console_clear = 8,
  SYS_console_present = 9,
  SYS_file_read = 10,
  SYS_file_write = 11,
  /* Like console_poll_event, but sleeps until an event arrives or
   * timeout_ms passes: returns 1 with an event, 0 on timeout. */
  SYS_console_wait_event = 12,
  SYS_window_open = 13,
  SYS_window_present = 14,
  SYS_window_menu = 15,
  SYS_text_width = 16,
  SYS_directory_read = 17,
  SYS_directory_create = 18,
  SYS_entry_rename = 19,
  SYS_open_path = 20,
  SYS_fs_generation = 21,
  /* A file, or a directory with everything in it. GEMOS_ERR_DENIED for
   * /Home, a system file or a *.ELF anywhere in the tree. */
  SYS_entry_delete = 22,
  /* (source path, destination path): a file, or a directory with
   * everything in it. The destination must not exist (GEMOS_ERR_EXIST);
   * a failed copy leaves nothing behind. */
  SYS_entry_copy = 23,
  /* Packages for Version Manager: include/gemos/package_abi.h */
  SYS_package_list = 24,
  SYS_package_install = 25,
  /* The installer, in setup mode: include/gemos/setup_abi.h */
  SYS_disk_list = 26,
  SYS_install = 27,
  SYS_restart = 28,
  /* The program's heap: include/gemos/memory_abi.h */
  SYS_memory = 29,
  /* Parts of files and their size: include/gemos/fs_abi.h */
  SYS_file_read_at = 30,
  SYS_file_write_at = 31,
  SYS_file_info = 32,
  SYS_canvas_open = 33,
  SYS_canvas_present = 34,
  SYS_canvas_text = 35,
  SYS_usb_directory = 36,
  SYS_usb_copy = 37,
  SYS_wallpaper = 38, /* gemos_wallpaper_t in wallpaper_abi.h */
  /* One asynchronous copy per process. The source is a path or a
   * gemos_usb_ref_t (third argument 0 or 1). Poll returns 1 while
   * pending, otherwise consumes the result. Cancel requests rollback. */
  SYS_copy_start = 39,
  SYS_copy_poll = 40,
  SYS_copy_cancel = 41,
  SYS_directory_read_sized = 42,
  SYS_usb_directory_sized = 43,
  SYS_files_media = 44,
  SYS_open_path_as = 45,
  SYS_window_actions = 46, /* gemos_window_menu_t, position supplied by WM */
  /* (handle, width, height): pixels for a window of drawing commands.
   * SYS_canvas_present fills them, GEMOS_DRAW_CANVAS shows them. */
  SYS_window_pixels = 47,
  SYS_window_sheet = 48,  /* include/gemos/sheet_abi.h */
  SYS_window_answer = 49,
  SYS_window_title = 50,  /* (handle, title) */
  /* (text, bytes | size << 16, width, uint32_t *used): how many of up to 512
   * bytes fit in width points, whole letters; used: how wide they are */
  SYS_text_fit = 51,
  /* One clipboard of text for every program, at most 128 KB:
   * put(text, bytes); get(buffer, capacity) returns its length */
  SYS_clipboard_put = 52,
  SYS_clipboard_get = 53,
  /* -1: returns 1 when the interface speaks Polish, 0 for English. 0 and 1
   * choose it, only while GemOS is being installed. */
  SYS_language = 54,
  /* (text, buffer, capacity): a text of the interface in the chosen language */
  SYS_words = 55,
  /* (name of kernel/ui/theme.h): the colour it stands for now, for a program
   * that draws pixels; GEMOS_WINDOW_COLORS tells when it changes */
  SYS_color = 56,
};

/* timeout_ms for SYS_console_wait_event: no timeout */
#define GEMOS_WAIT_FOREVER 0xFFFFFFFFU

enum {
  GEMOS_OK = 0,
  GEMOS_ERR_INVAL = -1,
  GEMOS_ERR_FAULT = -2,
  GEMOS_ERR_NOSYS = -3,
  GEMOS_ERR_TOO_BIG = -4,
  GEMOS_ERR_BUSY = -5,
  GEMOS_ERR_NOENT = -6,
  /* SYS_file_write: programs (*.ELF) and system files are read-only */
  GEMOS_ERR_DENIED = -7,
  GEMOS_ERR_EXIST = -8,
  GEMOS_ERR_NOFS = -9,
  /* the floppy drive is missing or empty */
  GEMOS_ERR_NO_DISK = -10,
  GEMOS_ERR_IO = -11,
  /* not FAT12, or a damaged package */
  GEMOS_ERR_FORMAT = -12,
  /* not enough RAM */
  GEMOS_ERR_NOMEM = -13,
  GEMOS_ERR_CANCELLED = -14,
};

#endif /* GEMOS_SYSCALL_ABI_H */
