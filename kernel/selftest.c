/*
 * Kernel self-test, built only into the self-test image (make selftest
 * compiles the kernel with -DGEMOS_SELFTEST). It runs as a kernel task
 * next to the GUI loop and logs one "[SELFTEST] PASS ..." or
 * "[SELFTEST] FAIL ..." line per check:
 *
 *   - the clock goes on while a task does nothing but ask for the time;
 *   - the heap and the small-object pool detect a double free, an
 *     overwritten block header and a write past the end of a block, and
 *     freed heap blocks merge with their free neighbours on both sides;
 *   - text drawn with a clip rectangle changes no pixel outside it;
 *   - malformed ELF images are rejected without leaking memory;
 *   - MEMTEST.ELF grows and shrinks its heap (SYS_memory), uses malloc,
 *     realloc, aligned_alloc and calloc, takes all the RAM it can get and
 *     gives it back: every page is free again when it has ended;
 *   - GemFS: directories, a 100 KB file, a 9 MB one written whole and in
 *     parts, replacing and deleting, errors, a
 *     write that fails part way, many entries in one directory; the ATA
 *     driver refuses writes to a disk GemFS did not mount; FILETEST.ELF
 *     (over 64 KB, started from GemFS) uses the file syscalls and may not
 *     change programs; files written on the first boot of a disk are
 *     checked on the next one (the harness boots twice); a program the
 *     loader rejects on GemFS runs from the kernel image, also when it
 *     is named with its path, as the File Explorer names it;
 *   - long file syscalls (LONGIO.ELF, with disk writes slowed down): the
 *     clock, other tasks and the GUI loop go on during one, three
 *     processes use two files at once without seeing half of a write, a
 *     process killed half way through a write ends at the next block and
 *     leaves the file as it was; the GUI keeps running while a request
 *     it submitted and the Explorer's folder read wait for GemFS;
 *   - every exception a Ring 3 program can raise ends only that program
 *     (FAULTS.ELF), while two FPUCHECK.ELF copies and this task keep their
 *     own FPU state;
 *
 * then "[SELFTEST] RESULT: ..." and the kernel stack high-water marks.
 * Last, it overflows its own kernel stack on purpose: the guard page below
 * the stack has to turn that into the double fault panic that names the
 * overflow. tools/smoke.sh --selftest boots the image and checks the log.
 */
#include "selftest.h"

#include "../apps/explorer/explorer.h"
#include "app/app_manager.h"
#include "console.h"
#include "fs/gemfs.h"
#include "fs/disk_work.h"
#include <gemos/paths.h>
#include "gfx/context.h"
#include "gfx/font/font.h"
#include "gui/wm/wm.h"
#include "include/gui_loop.h"
#include "include/heap.h"
#include "memory/kstack.h"
#include "memory/paging.h"
#include "memory/pool.h"
#include "process.h"
#include "scheduler.h"
#include "../drivers/ata.h"
#include "../drivers/pit.h"
#include "../drivers/serial.h"
#include <gemos/selftest_abi.h>
#include <string.h>

extern uint8_t _binary_faults_elf_start[];
extern uint8_t _binary_faults_elf_end[];
extern uint8_t _binary_fpucheck_elf_start[];
extern uint8_t _binary_fpucheck_elf_end[];
extern uint8_t _binary_filetest_elf_start[];
extern uint8_t _binary_filetest_elf_end[];
extern uint8_t _binary_longio_elf_start[];
extern uint8_t _binary_longio_elf_end[];
extern uint8_t _binary_memtest_elf_start[];
extern uint8_t _binary_memtest_elf_end[];
extern uint8_t _binary_uterm_image_bin_start[];
extern uint8_t _binary_uterm_image_bin_end[];
extern uint8_t _binary_usrsmoke_elf_start[];
extern uint8_t _binary_usrsmoke_elf_end[];

/* More than the self-test starts processes (about 20), so no record is
 * overwritten before the test waiting for it reads it. */
#define SELFTEST_EXIT_SLOTS 64
#define SELFTEST_WAIT_MS 10000U
#define HEAP_HEADER_SIZE 32U /* kernel/heap.c: header right before a block */
#define POOL_HEADER_SIZE 16U /* kernel/memory/pool.c */

typedef struct {
  uint32_t pid;
  int faulted;
  uint32_t vector;
  int32_t exit_code;
} selftest_exit_t;

/* Processes that ended, filled in by the reaper in the GUI task. */
static selftest_exit_t exits[SELFTEST_EXIT_SLOTS];
static uint32_t exit_count;

static uint32_t checks;
static uint32_t failures;
static uint32_t skipped;

/* A test program, patched before it is started */
static uint8_t image[8192];
static size_t image_size;

/* -- reporting ----------------------------------------------------------- */

/* Start a result line; the caller adds details and the newline. */
static int selftest_begin(int ok, const char *what) {
  checks++;
  if (!ok) {
    failures++;
  }
  serial_print(ok ? "[SELFTEST] PASS " : "[SELFTEST] FAIL ");
  serial_print(what);
  return ok;
}

static int selftest_check(int ok, const char *what) {
  selftest_begin(ok, what);
  serial_print("\n");
  return ok;
}

/* -- processes ------------------------------------------------------------ */

static void selftest_sleep(uint32_t ms) {
  scheduler_block_current(timer_get_ticks() + ms);
  scheduler_yield();
}

void selftest_process_exited(const struct process *process) {
  selftest_exit_t *slot = &exits[exit_count % SELFTEST_EXIT_SLOTS];

  slot->pid = process->pid;
  slot->faulted = process->state == PROC_FAULTED;
  slot->vector = process->fault_vector;
  slot->exit_code = process->exit_code;
  exit_count++;
}

static int selftest_find_exit(int pid, selftest_exit_t *out) {
  for (uint32_t i = 0; i < SELFTEST_EXIT_SLOTS && i < exit_count; ++i) {
    if (exits[i].pid == (uint32_t)pid) {
      *out = exits[i];
      return 1;
    }
  }
  return 0;
}

static int selftest_wait_exit_ms(int pid, selftest_exit_t *out,
                                 uint32_t timeout_ms) {
  uint64_t deadline = timer_get_ticks() + timeout_ms;

  for (;;) {
    if (selftest_find_exit(pid, out)) {
      return 1;
    }
    if (timer_get_ticks() >= deadline) {
      return 0;
    }
    selftest_sleep(5);
  }
}

static int selftest_wait_exit(int pid, selftest_exit_t *out) {
  return selftest_wait_exit_ms(pid, out, SELFTEST_WAIT_MS);
}

/* Copy a test program into image[] and write its test number. */
static int selftest_load(const uint8_t *start, const uint8_t *end,
                         uint32_t test_number) {
  size_t size = (size_t)(end - start);

  image_size = 0;
  if (size > sizeof(image)) {
    return 0;
  }
  memcpy(image, start, size);
  for (size_t i = 0; i + GEMOS_SELFTEST_MARKER_SIZE + 4U <= size; ++i) {
    if (memcmp(image + i, GEMOS_SELFTEST_MARKER,
               GEMOS_SELFTEST_MARKER_SIZE) == 0) {
      memcpy(image + i + GEMOS_SELFTEST_MARKER_SIZE, &test_number,
             sizeof(test_number));
      image_size = size;
      return 1;
    }
  }
  return 0;
}

static int selftest_spawn(const char *name, const uint8_t *start,
                          const uint8_t *end, uint32_t test_number) {
  if (!selftest_load(start, end, test_number)) {
    return -1;
  }
  return process_spawn_user_image(name, image, image_size);
}

/* -- clock ------------------------------------------------------------------- */

static uint64_t selftest_tsc(void) {
  uint32_t low, high;

  __asm__ volatile("rdtsc" : "=a"(low), "=d"(high));
  return ((uint64_t)high << 32) | low;
}

/* A task that waits by asking for the time over and over, as usb_delay()
 * does, must not hold the ticks up (irq_restore() in kernel/include/irq.h).
 * The yardstick is the CPU's own counter over as many ticks spent asleep. */
static void selftest_clock(void) {
  const uint32_t ticks = 50;
  uint64_t start_tick, start, asleep, awake;

  selftest_sleep(1); /* start right after a tick */
  start = selftest_tsc();
  selftest_sleep(ticks);
  asleep = selftest_tsc() - start;

  start_tick = timer_get_ticks();
  start = selftest_tsc();
  while (timer_get_ticks() - start_tick < ticks) {
  }
  awake = selftest_tsc() - start;
  selftest_check(awake < 10U * asleep,
                 "clock: ticks go on while a task keeps asking for the time");
}

/* -- heap and pool ---------------------------------------------------------- */

/* Errors reported so far; leaves the heap in report mode. */
static uint32_t heap_errors(void) { return heap_set_report_mode(1); }

/* Exactly one report since `before`, and about `what`. */
static int heap_reported(uint32_t before, const char *what) {
  const char *last = heap_last_error();

  return heap_errors() == before + 1 && last != NULL && strcmp(last, what) == 0;
}

static int heap_stats_equal(const heap_stats_t *a, const heap_stats_t *b) {
  return a->used_bytes == b->used_bytes && a->free_bytes == b->free_bytes &&
         a->largest_free == b->largest_free &&
         a->used_blocks == b->used_blocks && a->free_blocks == b->free_blocks;
}

static void selftest_heap(void) {
  const uint32_t merge_size = 512U * 1024U;
  /* capacity of a block of merge_size bytes: payload, canary, alignment */
  const uint32_t merge_capacity = (merge_size + 4U + 15U) & ~15U;
  heap_stats_t before, after;
  uint32_t errors;
  uint32_t saved;
  uint8_t *p, *a, *b, *c, *whole;
  int adjacent;

  heap_get_stats(&before);
  errors = heap_errors(); /* report mode from here on */

  p = kalloc(64);
  kfree(p);
  kfree(p);
  selftest_check(heap_reported(errors, "double free"),
                 "heap: double free detected");

  errors = heap_errors();
  p = kalloc(64);
  saved = *(uint32_t *)(p - HEAP_HEADER_SIZE);
  *(uint32_t *)(p - HEAP_HEADER_SIZE) = 0x12345678U;
  kfree(p);
  selftest_check(heap_reported(errors, "kfree with a corrupted block header"),
                 "heap: overwritten block header detected");
  *(uint32_t *)(p - HEAP_HEADER_SIZE) = saved;
  kfree(p);

  errors = heap_errors();
  p = kalloc(10);
  p[10] ^= 0xFFU; /* first byte of the canary behind the block */
  kfree(p);
  selftest_check(heap_reported(errors, "write past the end of a block"),
                 "heap: write past the end of a block detected");
  p[10] ^= 0xFFU;
  kfree(p);

  errors = heap_errors();
  kfree((void *)0x1000);
  selftest_check(heap_reported(errors, "kfree of a pointer outside the heap"),
                 "heap: free of a pointer outside the heap detected");

  errors = heap_errors();
  p = kalloc(256);
  memset(p, 0, 256);
  kfree(p + 64);
  selftest_check(heap_reported(errors, "kfree with a corrupted block header"),
                 "heap: free of a pointer into a block detected");
  kfree(p);

  /* Three neighbours from the big free block at the end of the heap. Freed
   * as a, c, b, they merge into one block only if b merges with both
   * neighbours: then a request for all of it gets exactly a back. */
  errors = heap_errors();
  a = kalloc(merge_size);
  b = kalloc(merge_size);
  c = kalloc(merge_size);
  adjacent = a != NULL && b == a + merge_capacity + HEAP_HEADER_SIZE &&
             c == b + merge_capacity + HEAP_HEADER_SIZE;
  kfree(a);
  kfree(c);
  kfree(b);
  whole = kalloc(3U * merge_capacity + 2U * HEAP_HEADER_SIZE - 4U);
  selftest_begin(adjacent && whole == a && heap_errors() == errors,
                 "heap: a freed block merges with free neighbours on both "
                 "sides");
  serial_print(adjacent ? "\n" : " (the three blocks were not adjacent)\n");
  kfree(whole);

  heap_get_stats(&after);
  heap_set_report_mode(0);
  selftest_check(heap_stats_equal(&before, &after),
                 "heap: statistics back to the start, nothing leaked");
}

static void selftest_pool(void) {
  static small_pool_t pool;
  const size_t size = 64U * 1024U;
  uint8_t *memory = kalloc(size);
  uint32_t errors = heap_errors();
  uint32_t saved;
  uint8_t *p, *q;

  pool_init(&pool, memory, size);
  p = pool_alloc(&pool, 24);
  pool_free(&pool, p);
  pool_free(&pool, p);
  selftest_check(heap_reported(errors, "double free in the small-object pool"),
                 "pool: double free detected");

  q = pool_alloc(&pool, 24);
  selftest_check(q == p, "pool: a freed block is handed out again");

  errors = heap_errors();
  saved = *(uint32_t *)(q - POOL_HEADER_SIZE);
  *(uint32_t *)(q - POOL_HEADER_SIZE) = 0;
  pool_free(&pool, q);
  selftest_check(
      heap_reported(errors, "free with a corrupted pool block header"),
      "pool: overwritten block header detected");
  *(uint32_t *)(q - POOL_HEADER_SIZE) = saved;
  pool_free(&pool, q);
  selftest_check(pool_in_use(&pool) == 0, "pool: every block back");

  heap_set_report_mode(0);
  kfree(memory);
}

/* -- graphics --------------------------------------------------------------- */

/* Text drawn with a clip rectangle changes no pixel outside it: a window's
 * text must not spill over its frame or other windows. */
static void selftest_text_clip(void) {
  enum { WIDTH = 200, HEIGHT = 60 };
  const uint32_t background = 0x00123456;
  uint32_t *pixels = (uint32_t *)kalloc(WIDTH * HEIGHT * sizeof(uint32_t));
  uint32_t inside = 0;
  uint32_t outside = 0;
  gfx_context_t ctx;
  rect_t clip;

  if (pixels == NULL) {
    selftest_check(0, "gfx: text stays inside the clip rectangle (no memory)");
    return;
  }
  for (uint32_t i = 0; i < WIDTH * HEIGHT; ++i) {
    pixels[i] = background;
  }
  gfx_init_context(&ctx, pixels, WIDTH, HEIGHT, WIDTH * 4, 32);
  gfx_set_clip(&ctx, 10, 5, 40, 15); /* logical, scaled by ui_scale */
  clip = ctx.clip_rect;
  /* far wider and taller than the clip, starting above and left of it */
  font_draw_text(&ctx, 0, 0, "WWWWWWWWWWWWWWWW", 14, 0xFFFFFF);
  for (int y = 0; y < HEIGHT; ++y) {
    for (int x = 0; x < WIDTH; ++x) {
      if (pixels[y * WIDTH + x] == background) {
        continue;
      }
      if (rect_contains(&clip, x, y)) {
        inside++;
      } else {
        outside++;
      }
    }
  }
  kfree(pixels);
  selftest_begin(inside > 0 && outside == 0,
                 "gfx: text stays inside the clip rectangle (");
  serial_print_dec(inside);
  serial_print(" pixels inside, ");
  serial_print_dec(outside);
  serial_print(" outside)\n");
}

/* -- ELF loader --------------------------------------------------------------- */

#define ELF_TYPE 16
#define ELF_ENTRY 24
#define ELF_PHOFF 28
#define ELF_PHENTSIZE 42
#define ELF_PHNUM 44
#define PHDR_SIZE 32
#define PHDR_OFFSET 4
#define PHDR_VADDR 8
#define PHDR_FILESZ 16
#define PHDR_MEMSZ 20

static uint32_t get32(const uint8_t *p) {
  uint32_t value;
  memcpy(&value, p, sizeof(value));
  return value;
}

static void put32(uint8_t *p, uint32_t value) { memcpy(p, &value, sizeof(value)); }

static void put16(uint8_t *p, uint16_t value) {
  memcpy(p, &value, sizeof(value));
}

static const char *const elf_cases[] = {
    "a file shorter than the ELF header",
    "a bad magic number",
    "a shared object (ET_DYN)",
    "program headers past the end (e_phoff + size wraps around)",
    "a wrong program header size",
    "too many program headers",
    "segment data past the end (p_offset + p_filesz wraps around)",
    "p_filesz larger than p_memsz",
    "a segment whose end wraps around",
    "a segment in kernel memory",
    "a segment over the user stack",
    "overlapping segments",
    "segments that share a page",
    "an entry point outside the segments",
};

static void selftest_elf_break(unsigned int index) {
  uint8_t *ph0 = image + get32(image + ELF_PHOFF);
  uint8_t *ph1 = ph0 + PHDR_SIZE;
  uint32_t text_end = get32(ph0 + PHDR_VADDR) + get32(ph0 + PHDR_MEMSZ);

  switch (index) {
  case 0: image_size = 40; break;
  case 1: image[1] = 'X'; break;
  case 2: put16(image + ELF_TYPE, 3); break;
  case 3: put32(image + ELF_PHOFF, 0xFFFFFFE0U); break;
  case 4: put16(image + ELF_PHENTSIZE, 16); break;
  case 5: put16(image + ELF_PHNUM, 0x100); break;
  case 6:
    put32(ph0 + PHDR_OFFSET, 0xFFFFFF00U);
    put32(ph0 + PHDR_FILESZ, 0x200U);
    put32(ph0 + PHDR_MEMSZ, 0x200U);
    break;
  case 7: put32(ph0 + PHDR_FILESZ, get32(ph0 + PHDR_MEMSZ) + 1U); break;
  case 8: put32(ph0 + PHDR_MEMSZ, 0xFFFFF000U); break;
  case 9: put32(ph0 + PHDR_VADDR, 0x00100000U); break;
  case 10: put32(ph1 + PHDR_VADDR, PAGING_USER_STACK_TOP - PAGE_SIZE); break;
  case 11: put32(ph1 + PHDR_VADDR, get32(ph0 + PHDR_VADDR)); break;
  case 12:
    put32(ph1 + PHDR_VADDR, (text_end & (PAGE_SIZE - 1U)) != 0 ? text_end
                                                              : text_end - 16U);
    break;
  case 13: put32(image + ELF_ENTRY, 0x03000000U); break;
  }
}

static void selftest_elf(void) {
  heap_stats_t before, after;
  uint32_t frames = page_frames_free();
  selftest_exit_t exit;
  int pid;

  selftest_load(_binary_fpucheck_elf_start, _binary_fpucheck_elf_end, 0);
  if (!selftest_check(image_size != 0 && image[ELF_PHNUM] == 2,
                      "elf: FPUCHECK.ELF has two program headers")) {
    return;
  }

  heap_get_stats(&before);
  for (unsigned int i = 0; i < sizeof(elf_cases) / sizeof(elf_cases[0]); ++i) {
    selftest_load(_binary_fpucheck_elf_start, _binary_fpucheck_elf_end, 0);
    selftest_elf_break(i);
    pid = process_spawn_user_image("BROKEN.ELF", image, image_size);
    selftest_begin(pid < 0, "elf: rejects ");
    serial_print(elf_cases[i]);
    serial_print("\n");
    if (pid >= 0) {
      process_kill_pid((uint32_t)pid, -1);
    }
  }
  heap_get_stats(&after);
  selftest_check(heap_stats_equal(&before, &after) &&
                     page_frames_free() == frames,
                 "elf: rejected images leak no heap memory or page frames");

  pid = selftest_spawn("FPUCHECK.ELF", _binary_fpucheck_elf_start,
                       _binary_fpucheck_elf_end, 0);
  selftest_check(pid >= 0 && selftest_wait_exit(pid, &exit) && !exit.faulted &&
                     exit.exit_code == GEMOS_FPUCHECK_OK,
                 "elf: the unmodified image loads and runs");
}

/* -- program memory ------------------------------------------------------- */

static const char *const memtest_steps[GEMOS_MEMTEST_STEPS] = {
    "passed every step",
    "got wrong numbers from SYS_memory",
    "could not grow or shrink its heap directly",
    "was allowed a heap above the limit",
    "lost the contents of small blocks",
    "lost contents in realloc",
    "got a wrongly aligned block from aligned_alloc",
    "got memory from calloc that was not zero",
    "lost the contents of its 1 MB blocks",
    "did not give the freed memory back",
};

/* MEMTEST.ELF takes all the RAM it can get, 1 MB at a time; the RAM is all
 * back when it has ended. */
static void selftest_memory(void) {
  uint32_t frames = page_frames_free();
  selftest_exit_t exit;
  int ended;
  int pid;

  pid = process_spawn_user_image(
      "MEMTEST.ELF", _binary_memtest_elf_start,
      (size_t)(_binary_memtest_elf_end - _binary_memtest_elf_start));
  ended = pid >= 0 && selftest_wait_exit_ms(pid, &exit, 120000U);
  selftest_begin(ended && !exit.faulted && exit.exit_code == GEMOS_MEMTEST_OK,
                 "memory: MEMTEST.ELF ");
  if (pid < 0) {
    serial_print("did not start\n");
  } else if (!ended) {
    serial_print("did not end\n");
    process_kill_pid((uint32_t)pid, -1);
  } else if (exit.faulted) {
    serial_print("faulted with vector ");
    serial_print_dec(exit.vector);
    serial_print("\n");
  } else if (exit.exit_code >= 0 && exit.exit_code < GEMOS_MEMTEST_STEPS) {
    serial_print(memtest_steps[exit.exit_code]);
    serial_print("\n");
  } else {
    serial_print("exited with code ");
    serial_print_dec((uint32_t)exit.exit_code);
    serial_print("\n");
  }
  selftest_check(page_frames_free() == frames,
                 "memory: every page MEMTEST.ELF had is free again");
}

/* -- GemFS --------------------------------------------------------------------- */

#define FS_BIG_SIZE (100U * 1024U) /* 25 blocks: 12 direct, 13 indirect */
#define FS_MANY 70U                /* two directory blocks of 64 entries */
#define PERSIST_NOTE "/persist/a/b/note.txt"
#define PERSIST_TEXT "Written by the GemOS self-test; the next boot reads it.\n"

static gemfs_entry_t listed_entry;

static void selftest_keep_entry(void *ctx, const gemfs_entry_t *entry) {
  (void)ctx;
  listed_entry = *entry;
}

static int selftest_memory_source(void *ctx, uint32_t offset, void *dst,
                                  uint32_t len) {
  memcpy(dst, (const uint8_t *)ctx + offset, len);
  return 0;
}

/* Gives up on the third block of a write. */
static int selftest_failing_source(void *ctx, uint32_t offset, void *dst,
                                   uint32_t len) {
  (void)ctx;
  memset(dst, 0xEE, len);
  return offset >= 2U * GEMFS_BLOCK_SIZE;
}

/* Every directory of path, like mkdir -p. */
static int selftest_mkdirs(const char *path) {
  char partial[GEMFS_PATH_MAX];
  size_t length = strlen(path);

  if (length >= sizeof(partial)) {
    return 0;
  }
  for (size_t i = 1; i <= length; ++i) {
    if (path[i] == '/' || path[i] == '\0') {
      int result;

      memcpy(partial, path, i);
      partial[i] = '\0';
      result = gemfs_mkdir(partial);
      if (result != GEMFS_OK && result != GEMFS_ERR_EXIST) {
        return 0;
      }
    }
  }
  return 1;
}

/* The file is exactly size bytes of data (NULL: the FILETEST table). */
static int selftest_file_is(const char *path, const uint8_t *data,
                            uint32_t size) {
  static uint8_t chunk[GEMFS_BLOCK_SIZE];
  gemfs_stat_t stat;

  if (gemfs_stat(path, &stat) != GEMFS_OK || stat.type != GEMFS_TYPE_FILE ||
      stat.size != size) {
    return 0;
  }
  for (uint32_t offset = 0; offset < size; offset += GEMFS_BLOCK_SIZE) {
    uint32_t length = size - offset < GEMFS_BLOCK_SIZE ? size - offset
                                                        : GEMFS_BLOCK_SIZE;

    if (gemfs_read(stat.inode, offset, chunk, length) != (int)length) {
      return 0;
    }
    for (uint32_t i = 0; i < length; ++i) {
      uint32_t at = offset + i;

      if (chunk[i] != (data != NULL ? data[at]
                                    : (uint8_t)GEMOS_FILETEST_BYTE(at))) {
        return 0;
      }
    }
  }
  return 1;
}

/* The first boot of a disk writes a file; the harness boots it again and
 * this checks that file and the ones FILETEST.ELF wrote. */
static void selftest_fs_persist(void) {
  static const char text[] = PERSIST_TEXT;
  static const char note[] = GEMOS_FILETEST_NOTE_TEXT;
  gemfs_stat_t stat;

  if (gemfs_stat(PERSIST_NOTE, &stat) == GEMFS_OK) {
    selftest_check(selftest_file_is(PERSIST_NOTE, (const uint8_t *)text,
                                    sizeof(text) - 1U),
                   "fs: after a reboot, " PERSIST_NOTE " (from the kernel) "
                   "is intact");
    selftest_check(selftest_file_is(GEMOS_FILETEST_BIG, NULL,
                                    GEMOS_FILETEST_SIZE) &&
                       selftest_file_is(GEMOS_FILETEST_NOTE,
                                        (const uint8_t *)note,
                                        sizeof(note) - 1U),
                   "fs: after a reboot, the files FILETEST.ELF wrote are "
                   "intact");
    return;
  }
  selftest_check(selftest_mkdirs("/persist/a/b") &&
                     gemfs_write(PERSIST_NOTE, text, sizeof(text) - 1U, 0,
                                 0) == (int)(sizeof(text) - 1U),
                 "fs: wrote " PERSIST_NOTE " for the next boot to check");
}

static int selftest_fs_names(uint8_t *big, uint8_t *back) {
  char path[GEMFS_PATH_MAX + 8];
  gemfs_stat_t stat;

  /* a 56-byte name, and a path of GEMFS_PATH_MAX bytes */
  strcpy(path, "/selftest/");
  memset(path + 10, 'n', 56);
  path[66] = '\0';
  if (gemfs_write(path, big, 10, 0, 0) != GEMFS_ERR_NAME) {
    return 0;
  }
  memset(path, 'p', GEMFS_PATH_MAX);
  path[0] = '/';
  path[GEMFS_PATH_MAX] = '\0';
  if (gemfs_stat(path, &stat) != GEMFS_ERR_NAME) {
    return 0;
  }
  return gemfs_write("/selftest/a", big, 10, 0, 0) == GEMFS_ERR_ISDIR &&
         gemfs_stat("/selftest/a", &stat) == GEMFS_OK &&
         gemfs_read(stat.inode, 0, back, 10) == GEMFS_ERR_ISDIR &&
         gemfs_stat("/selftest/none", &stat) == GEMFS_ERR_NOENT &&
         gemfs_write("/selftest/a/b/big.bin/x", big, 10, 0, 0) ==
             GEMFS_ERR_NOTDIR &&
         gemfs_stat("/selftest/../selftest", &stat) == GEMFS_ERR_NAME &&
         gemfs_write("/selftest//x", big, 10, 0, 0) == GEMFS_ERR_NAME &&
         gemfs_write("/selftest/huge", big, GEMFS_MAX_FILE_SIZE + 1U, 0, 0) ==
             GEMFS_ERR_TOOBIG &&
         gemfs_delete("/") == GEMFS_ERR_NAME;
}

/* FS_MANY files, three deleted and two written again into the gaps: the
 * others must all still be there. */
static int selftest_fs_many(void) {
  char path[32];
  uint32_t value;
  gemfs_stat_t stat;
  int ok = gemfs_mkdir("/selftest/many") == GEMFS_OK;

  for (uint32_t i = 0; i < FS_MANY && ok; ++i) {
    strcpy(path, "/selftest/many/f00");
    path[16] = (char)('0' + i / 10U);
    path[17] = (char)('0' + i % 10U);
    ok = gemfs_write(path, &i, sizeof(i), 0, 0) == (int)sizeof(i);
  }
  uint32_t generation = gemfs_generation();
  selftest_check(ok && gemfs_rename("/selftest/many/f65", "f02") == GEMFS_ERR_EXIST &&
                     gemfs_generation() == generation &&
                     gemfs_rename("/selftest/many/f65", "renamed") == GEMFS_OK &&
                     gemfs_stat("/selftest/many/f65", &stat) == GEMFS_ERR_NOENT &&
                     gemfs_rename("/selftest/many/renamed", "f65") == GEMFS_OK,
                 "fs: rename in the second directory block refuses a name in the first");
  ok = ok && gemfs_list("/selftest/many", NULL, NULL, NULL) == (int)FS_MANY &&
       gemfs_delete("/selftest/many/f03") == GEMFS_OK &&
       gemfs_delete("/selftest/many/f63") == GEMFS_OK &&
       gemfs_delete("/selftest/many/f64") == GEMFS_OK &&
       gemfs_list("/selftest/many", NULL, NULL, NULL) == (int)FS_MANY - 3 &&
       gemfs_write("/selftest/many/f03", "\x03\0\0\0", 4, 0, 0) == 4 &&
       gemfs_write("/selftest/many/f63", "\x3F\0\0\0", 4, 0, 0) == 4;
  for (uint32_t i = 0; i < FS_MANY && ok; ++i) {
    strcpy(path, "/selftest/many/f00");
    path[16] = (char)('0' + i / 10U);
    path[17] = (char)('0' + i % 10U);
    if (i == 64U) {
      ok = gemfs_stat(path, &stat) == GEMFS_ERR_NOENT;
      continue;
    }
    ok = gemfs_stat(path, &stat) == GEMFS_OK &&
         gemfs_read(stat.inode, 0, &value, sizeof(value)) ==
             (int)sizeof(value) &&
         value == i;
  }
  return ok && gemfs_list("/selftest/many", NULL, NULL, NULL) == (int)FS_MANY - 1;
}

static void selftest_fs_rename(const uint8_t *contents) {
  const char *original = "/selftest/a/b/big.bin";
  const char *renamed = "/selftest/a/b/saved data.bin";
  gemfs_stat_t before, after;
  uint32_t generation = gemfs_generation();
  gemfs_usage_t usage, renamed_usage;
  char long_name[GEMFS_NAME_MAX + 2];
  memset(long_name, 'x', sizeof(long_name) - 1);
  long_name[sizeof(long_name) - 1] = '\0';

  selftest_check(gemfs_rename(original, "big.bin") == GEMFS_OK &&
                     gemfs_rename(original, "") == GEMFS_ERR_NAME &&
                     gemfs_rename(original, "..") == GEMFS_ERR_NAME &&
                     gemfs_rename(original, "sub/file") == GEMFS_ERR_NAME &&
                     gemfs_rename(original, long_name) == GEMFS_ERR_NAME &&
                     gemfs_rename("/", "new root") == GEMFS_ERR_NAME &&
                     gemfs_rename("/selftest/absent", "new") == GEMFS_ERR_NOENT &&
                     gemfs_generation() == generation,
                 "fs: empty, reserved, overlong and missing rename targets leave the disk generation alone");

  selftest_check(gemfs_usage(&usage) == GEMFS_OK &&
                     gemfs_stat(original, &before) == GEMFS_OK &&
                     gemfs_rename(original, "saved data.bin") == GEMFS_OK &&
                     gemfs_generation() == generation + 1U &&
                     gemfs_stat(original, &after) == GEMFS_ERR_NOENT &&
                     gemfs_stat(renamed, &after) == GEMFS_OK &&
                     before.inode == after.inode && before.size == after.size &&
                     before.flags == after.flags && before.version == after.version &&
                     selftest_file_is(renamed, contents, FS_BIG_SIZE) &&
                     gemfs_usage(&renamed_usage) == GEMFS_OK &&
                     usage.free_blocks == renamed_usage.free_blocks &&
                     usage.free_inodes == renamed_usage.free_inodes &&
                     gemfs_rename(renamed, "big.bin") == GEMFS_OK,
                 "fs: renaming a file with indirect blocks preserves its inode and contents");
  selftest_check(gemfs_rename("/selftest/a/b/", "renamed dir") == GEMFS_OK &&
                     gemfs_stat(original, &after) == GEMFS_ERR_NOENT &&
                     selftest_file_is("/selftest/a/renamed dir/big.bin", contents,
                                      FS_BIG_SIZE) &&
                     gemfs_rename("/selftest/a/renamed dir", "b") == GEMFS_OK,
                 "fs: a renamed directory keeps its descendants");

  char deep[GEMFS_PATH_MAX] = "/selftest/a/b/";
  size_t prefix = strlen(deep);
  memset(deep + prefix, 'x', GEMFS_NAME_MAX);
  deep[prefix + GEMFS_NAME_MAX] = '/';
  memset(deep + prefix + GEMFS_NAME_MAX + 1, 'y', GEMFS_NAME_MAX);
  deep[prefix + 2 * GEMFS_NAME_MAX + 1] = '\0';
  int kept = selftest_mkdirs(deep) &&
             gemfs_rename("/selftest/a", "longer") == GEMFS_ERR_NAME &&
             gemfs_stat(deep, &after) == GEMFS_OK;
  deep[prefix + GEMFS_NAME_MAX] = '\0';
  selftest_check(kept && gemfs_delete(deep) == GEMFS_OK,
                 "fs: a rename cannot make a descendant path too long");
}

/* -- big files ---------------------------------------------------------------- */

/* A file past the second table under the double-indirect block (GemFS v4),
 * written whole, then in parts: a range in the middle, an append, a write
 * that fails half way. Every byte is checked after each step, and a copy
 * too; deleting both gives every block back. */
#define BIG_DIR "/bigfiles"
#define BIG_FILE "/bigfiles/photo.raw"
#define BIG_COPY "/bigfiles/copy.raw"
#define BIG_SIZE (9U * 1024U * 1024U + 1234U)
#define BIG_PART_AT (5U * 1024U * 1024U - 100U)
#define BIG_PART_LEN 300000U
#define BIG_APPEND 70000U

static uint8_t big_byte(uint32_t at, uint32_t pass) {
  return (uint8_t)(at * 13U + (at >> 12) * 7U + pass * 101U);
}

/* which write the byte at `at` came from */
static uint32_t big_pass(uint32_t at) {
  if (at >= BIG_SIZE) {
    return 2U;
  }
  return at >= BIG_PART_AT && at < BIG_PART_AT + BIG_PART_LEN ? 1U : 0U;
}

typedef struct {
  uint32_t base;    /* the file offset of the source's first byte */
  uint32_t pass;
  uint32_t fail_at; /* fail on the block with this offset, 0 = never */
  uint32_t parts;   /* 1 once the middle and the end are written */
  int ok;
} big_io_t;

static int big_source(void *ctx, uint32_t offset, void *dst, uint32_t len) {
  big_io_t *io = (big_io_t *)ctx;
  uint8_t *out = (uint8_t *)dst;

  if (io->fail_at != 0U && io->base + offset + len > io->fail_at) {
    return -1;
  }
  for (uint32_t i = 0; i < len; ++i) {
    out[i] = big_byte(io->base + offset + i, io->pass);
  }
  return 0;
}

static int big_sink(void *ctx, uint32_t offset, const void *src, uint32_t len) {
  big_io_t *io = (big_io_t *)ctx;
  const uint8_t *in = (const uint8_t *)src;

  for (uint32_t i = 0; i < len && io->ok; ++i) {
    uint32_t at = io->base + offset + i;

    if (in[i] != big_byte(at, io->parts ? big_pass(at) : 0U)) {
      io->ok = 0;
    }
  }
  return 0;
}

static int big_matches(const char *path, uint32_t size, uint32_t parts) {
  big_io_t io = {0, 0, 0, parts, 1};
  gemfs_stat_t stat;

  return gemfs_stat(path, &stat) == GEMFS_OK && stat.size == size &&
         gemfs_read_part(path, 0, size + 5000U, big_sink, &io) == (int)size &&
         io.ok;
}

static int big_write_part(uint32_t at, uint32_t len, uint32_t pass,
                          uint32_t fail_at) {
  big_io_t io = {at, pass, fail_at, 0, 1};

  return gemfs_write_part(BIG_FILE, at, len, big_source, &io);
}

static void selftest_fs_big(void) {
  gemfs_usage_t before, middle, after;
  big_io_t whole = {0, 0, 0, 0, 1};
  big_io_t tail = {BIG_SIZE + BIG_APPEND - 5U, 0, 0, 1, 1};
  uint32_t size = BIG_SIZE + BIG_APPEND;
  int ok;

  ok = gemfs_usage(&before) == GEMFS_OK && gemfs_mkdir(BIG_DIR) == GEMFS_OK &&
       gemfs_write_from(BIG_FILE, BIG_SIZE, big_source, &whole, 0, 0) ==
           (int)BIG_SIZE;
  selftest_check(ok && big_matches(BIG_FILE, BIG_SIZE, 0),
                 "fs: a 9 MB file (double-indirect block, two tables under "
                 "it) reads back byte for byte");
  ok = ok && big_write_part(BIG_PART_AT, BIG_PART_LEN, 1, 0) ==
                 (int)BIG_PART_LEN &&
       big_write_part(BIG_SIZE, BIG_APPEND, 2, 0) == (int)BIG_APPEND;
  selftest_check(ok && big_matches(BIG_FILE, size, 1),
                 "fs: 300 KB written into the middle and 70 KB appended, the "
                 "rest of the file as it was");
  ok = ok && gemfs_usage(&middle) == GEMFS_OK &&
       big_write_part(BIG_PART_AT - 4096U, 600000U, 3, BIG_PART_AT + 8192U) ==
           GEMFS_ERR_SOURCE &&
       big_write_part(size + 1U, 10, 3, 0) == GEMFS_ERR_TOOBIG &&
       gemfs_usage(&after) == GEMFS_OK &&
       after.free_blocks == middle.free_blocks;
  selftest_check(ok && big_matches(BIG_FILE, size, 1),
                 "fs: a part write that fails half way, or past the end, "
                 "changes nothing and keeps no block");
  selftest_check(ok && gemfs_read_part(BIG_FILE, size - 5U, 100, big_sink,
                                       &tail) == 5 &&
                     tail.ok &&
                     gemfs_read_part(BIG_FILE, size, 100, big_sink, &tail) ==
                         0,
                 "fs: a read at the end of the big file gets the last bytes, "
                 "past it none");
  ok = ok && gemfs_copy_user(BIG_FILE, BIG_COPY) == GEMFS_OK;
  selftest_check(ok && big_matches(BIG_COPY, size, 1),
                 "fs: a copy of the big file is the same byte for byte");
  ok = gemfs_delete(BIG_DIR) == GEMFS_OK && gemfs_usage(&after) == GEMFS_OK;
  selftest_check(ok && after.free_blocks == before.free_blocks &&
                     after.free_inodes == before.free_inodes,
                 "fs: deleting the big files gives every block and inode "
                 "back");
}

static void selftest_fs_api(void) {
  gemfs_usage_t before, with_dirs, after, now;
  gemfs_stat_t stat;
  uint8_t *big = (uint8_t *)kalloc(FS_BIG_SIZE);
  uint8_t *back = (uint8_t *)kalloc(FS_BIG_SIZE);
  int ok;

  if (!selftest_check(big != NULL && back != NULL,
                      "fs: memory for the file tests")) {
    kfree(big);
    kfree(back);
    return;
  }
  for (uint32_t i = 0; i < FS_BIG_SIZE; ++i) {
    big[i] = (uint8_t)(i * 7U + (i >> 12));
  }
  (void)gemfs_delete("/selftest"); /* left over from a failed run */
  (void)gemfs_usage(&before);

  ok = gemfs_mkdir("/selftest") == GEMFS_OK &&
       gemfs_mkdir("/selftest/a") == GEMFS_OK &&
       gemfs_mkdir("/selftest/a/b") == GEMFS_OK &&
       gemfs_stat("/selftest/a/b", &stat) == GEMFS_OK &&
       stat.type == GEMFS_TYPE_DIR;
  selftest_check(ok, "fs: mkdir /selftest, /selftest/a, /selftest/a/b");
  selftest_check(gemfs_mkdir("/selftest/a") == GEMFS_ERR_EXIST &&
                     gemfs_mkdir("/selftest/x/y") == GEMFS_ERR_NOENT,
                 "fs: mkdir of a taken name or in a missing directory fails");
  (void)gemfs_usage(&with_dirs);

  ok = gemfs_write("/selftest/a/b/big.bin", big, FS_BIG_SIZE, 0, 0) ==
           (int)FS_BIG_SIZE &&
       gemfs_stat("/selftest/a/b/big.bin", &stat) == GEMFS_OK &&
       stat.size == FS_BIG_SIZE &&
       gemfs_read(stat.inode, 0, back, FS_BIG_SIZE) == (int)FS_BIG_SIZE &&
       memcmp(big, back, FS_BIG_SIZE) == 0;
  /* reads across a block, across the last direct block, past the end */
  ok = ok && gemfs_read(stat.inode, 4090U, back, 20) == 20 &&
       memcmp(big + 4090U, back, 20) == 0 &&
       gemfs_read(stat.inode, 12U * GEMFS_BLOCK_SIZE - 5U, back, 10) == 10 &&
       memcmp(big + 12U * GEMFS_BLOCK_SIZE - 5U, back, 10) == 0 &&
       gemfs_read(stat.inode, FS_BIG_SIZE - 3U, back, 10) == 3 &&
       gemfs_read(stat.inode, FS_BIG_SIZE, back, 10) == 0;
  (void)gemfs_usage(&after);
  /* 25 data blocks, the indirect block, and the first block of the empty
   * directory /selftest/a/b */
  selftest_check(ok && with_dirs.free_blocks - after.free_blocks == 27U &&
                     with_dirs.free_inodes - after.free_inodes == 1U,
                 "fs: a 100 KB file in /selftest/a/b reads back and takes 25 "
                 "data blocks, the indirect one and a directory block");
  selftest_fs_rename(big);

  ok = gemfs_write("/selftest/a/b/big.bin", big + 1, 5000, 0, 0) == 5000 &&
       gemfs_stat("/selftest/a/b/big.bin", &stat) == GEMFS_OK &&
       stat.size == 5000 &&
       gemfs_read(stat.inode, 0, back, FS_BIG_SIZE) == 5000 &&
       memcmp(big + 1, back, 5000) == 0;
  (void)gemfs_usage(&after);
  selftest_check(ok && with_dirs.free_blocks - after.free_blocks == 3U &&
                     with_dirs.free_inodes - after.free_inodes == 1U,
                 "fs: replacing it with 5000 bytes frees the old blocks");

  ok = gemfs_write_from("/selftest/a/b/big.bin", 10000,
                        selftest_failing_source, NULL, 0, 0) ==
           GEMFS_ERR_SOURCE &&
       gemfs_stat("/selftest/a/b/big.bin", &stat) == GEMFS_OK &&
       stat.size == 5000 &&
       gemfs_read(stat.inode, 0, back, FS_BIG_SIZE) == 5000 &&
       memcmp(big + 1, back, 5000) == 0;
  (void)gemfs_usage(&now);
  selftest_check(ok && now.free_blocks == after.free_blocks &&
                     now.free_inodes == after.free_inodes,
                 "fs: a write that fails part way keeps the old contents "
                 "and gives its blocks back");

  ok = gemfs_list("/selftest/a", selftest_keep_entry, NULL, NULL) == 1 &&
       strcmp(listed_entry.name, "b") == 0 &&
       listed_entry.type == GEMFS_TYPE_DIR &&
       gemfs_list("/selftest/a/b", selftest_keep_entry, NULL, NULL) == 1 &&
       strcmp(listed_entry.name, "big.bin") == 0 &&
       listed_entry.type == GEMFS_TYPE_FILE;
  selftest_check(ok, "fs: listing /selftest/a and /selftest/a/b");

  selftest_check(selftest_fs_names(big, back),
                 "fs: errors for a directory, a missing file, a file used as "
                 "a directory, bad names, a file over 4 MB, the root");
  selftest_check(selftest_fs_many(),
                 "fs: 70 files in one directory (two blocks); with three "
                 "deleted and two written again all others are found");

  ok = gemfs_write_user("/selftest/X.ELF", 10, selftest_memory_source, big) ==
           GEMFS_ERR_DENIED &&
       gemfs_write_user("/selftest/y.eLf", 10, selftest_memory_source, big) ==
           GEMFS_ERR_DENIED &&
       gemfs_write("/selftest/system.txt", big, 10, GEMFS_FLAG_SYSTEM, 1) ==
           10 &&
       gemfs_write_user("/selftest/system.txt", 10, selftest_memory_source,
                        big + 1) == GEMFS_ERR_DENIED &&
       gemfs_write_user("/selftest/system.txt/", 10, selftest_memory_source,
                        big + 1) == GEMFS_ERR_DENIED &&
       gemfs_rename("/selftest/system.txt", "renamed.txt") == GEMFS_ERR_DENIED &&
       selftest_file_is("/selftest/system.txt", big, 10) &&
       gemfs_stat("/selftest/X.ELF", &stat) == GEMFS_ERR_NOENT &&
       gemfs_write_user("/selftest/user.txt", 10, selftest_memory_source,
                        big) == 10;
  selftest_check(ok, "fs: process writes to *.ELF names and system files "
                     "are refused, others go through");

  /* copy and delete for processes */
  gemfs_usage_t before_copy, after_copy;
  /* big.bin holds 5000 bytes by now: a fresh 100 KB file to copy */
  ok = gemfs_write("/selftest/a/b/source.bin", big, FS_BIG_SIZE, 0, 0) ==
       (int)FS_BIG_SIZE;
  (void)gemfs_usage(&before_copy);
  ok = ok &&
       gemfs_copy_user("/selftest/a/b/source.bin", "/selftest/a/b/big copy.bin") ==
           GEMFS_OK &&
       selftest_file_is("/selftest/a/b/big copy.bin", big, FS_BIG_SIZE) &&
       gemfs_copy_user("/selftest/a/b/source.bin", "/selftest/a/b/big copy.bin") ==
           GEMFS_ERR_EXIST &&
       gemfs_copy_user("/selftest/a", "/selftest/a copy") == GEMFS_OK &&
       selftest_file_is("/selftest/a copy/b/source.bin", big, FS_BIG_SIZE) &&
       selftest_file_is("/selftest/a copy/b/big.bin", big + 1, 5000) &&
       selftest_file_is("/selftest/a copy/b/big copy.bin", big, FS_BIG_SIZE) &&
       gemfs_copy_user("/selftest/a", "/selftest/a/b/inside") == GEMFS_ERR_NAME &&
       gemfs_copy_user("/selftest/a", "/selftest/a") == GEMFS_ERR_EXIST &&
       gemfs_copy_user("/selftest/user.txt", "/selftest/user.ELF") ==
           GEMFS_ERR_DENIED &&
       gemfs_copy_user("/selftest/system.txt", "/selftest/copy.txt") ==
           GEMFS_ERR_DENIED &&
       gemfs_copy_user("/selftest", "/selftest copy") == GEMFS_ERR_DENIED &&
       gemfs_stat("/selftest copy", &stat) == GEMFS_ERR_NOENT &&
       gemfs_stat("/selftest/user.ELF", &stat) == GEMFS_ERR_NOENT &&
       gemfs_stat("/selftest/copy.txt", &stat) == GEMFS_ERR_NOENT;
  selftest_check(ok, "fs: copies of a file with an indirect block and of a "
                     "tree match; programs, system files, an existing target "
                     "and a folder into itself are refused");

  /* a copy that fails half way leaves nothing: the deepest path no longer
   * fits under the longer name */
  char deep_copy[GEMFS_PATH_MAX] = "/selftest/d/";
  size_t at = strlen(deep_copy);
  memset(deep_copy + at, 'x', GEMFS_NAME_MAX);
  deep_copy[at + GEMFS_NAME_MAX] = '/';
  memset(deep_copy + at + GEMFS_NAME_MAX + 1, 'y', 40);
  deep_copy[at + GEMFS_NAME_MAX + 41] = '\0';
  gemfs_usage_t before_failed, after_failed;
  ok = selftest_mkdirs(deep_copy) &&
       gemfs_usage(&before_failed) == GEMFS_OK &&
       gemfs_copy_user("/selftest/d", "/selftest/d with a much longer name") ==
           GEMFS_ERR_NAME &&
       gemfs_stat("/selftest/d with a much longer name", &stat) == GEMFS_ERR_NOENT &&
       gemfs_usage(&after_failed) == GEMFS_OK &&
       after_failed.free_blocks == before_failed.free_blocks &&
       after_failed.free_inodes == before_failed.free_inodes &&
       gemfs_delete_user("/selftest/d") == GEMFS_OK;
  selftest_check(ok, "fs: a copy that fails half way is taken back whole");

  ok = gemfs_delete_user("/selftest") == GEMFS_ERR_DENIED &&
       gemfs_delete_user("/selftest/system.txt") == GEMFS_ERR_DENIED &&
       gemfs_delete_user("/") == GEMFS_ERR_NAME &&
       gemfs_stat("/selftest/system.txt", &stat) == GEMFS_OK &&
       gemfs_delete_user("/selftest/a copy") == GEMFS_OK &&
       gemfs_delete_user("/selftest/a/b/big copy.bin") == GEMFS_OK &&
       gemfs_stat("/selftest/a copy", &stat) == GEMFS_ERR_NOENT &&
       selftest_file_is("/selftest/a/b/source.bin", big, FS_BIG_SIZE);
  (void)gemfs_usage(&after_copy);
  selftest_check(ok && after_copy.free_blocks == before_copy.free_blocks &&
                     after_copy.free_inodes == before_copy.free_inodes,
                 "fs: process deletes refuse trees with system files and free "
                 "every block and inode of the copies");

  ok = gemfs_delete("/selftest") == GEMFS_OK &&
       gemfs_stat("/selftest", &stat) == GEMFS_ERR_NOENT &&
       gemfs_stat("/selftest/a/b/big.bin", &stat) == GEMFS_ERR_NOENT;
  (void)gemfs_usage(&after);
  selftest_check(ok && after.free_blocks == before.free_blocks &&
                     after.free_inodes == before.free_inodes,
                 "fs: deleting /selftest removes the whole tree and frees "
                 "every block and inode");
  kfree(big);
  kfree(back);
}

/* Disks other than the mounted one are read-only. The harness attaches one
 * without GemFS; writing its first sector back unchanged must fail. */
static void selftest_fs_write_gate(void) {
  static uint8_t sector[512];
  int tested = 0;
  int refused = 1;

  for (int device = 0; device < ATA_MAX_DEVICES; ++device) {
    if (ata_get_device(device) == NULL || device == gemfs_device() ||
        ata_read(device, 0, 1, sector) != ATA_OK) {
      continue; /* absent, the GemFS disk or unreadable */
    }
    tested++;
    if (ata_write(device, 0, 1, sector) != ATA_ERR_READ_ONLY) {
      refused = 0;
    }
  }
  selftest_check(tested > 0 && refused,
                 "fs: the ATA driver refuses writes to a disk GemFS did not "
                 "mount");
}

static const char *const filetest_steps[] = {
    "passed every step",
    "found its table damaged",
    "could not write " GEMOS_FILETEST_BIG,
    "read " GEMOS_FILETEST_BIG " back wrong",
    "failed on " GEMOS_FILETEST_NOTE,
    "could not read UTERM.ELF",
    "was allowed to overwrite UTERM.ELF",
    "was allowed to create uterm.elf",
    "was allowed to write \"UTERM.ELF/\"",
    "was allowed to create /fstest/NEW.ELF",
    "got no GEMOS_ERR_NOENT for a missing directory",
    "did not get its path and argument in argc and argv",
};

static void selftest_fs_filetest(void) {
  uint32_t size =
      (uint32_t)(_binary_filetest_elf_end - _binary_filetest_elf_start);
  uint32_t uterm_size = (uint32_t)(_binary_uterm_image_bin_end -
                                   _binary_uterm_image_bin_start);
  gemfs_stat_t stat;
  selftest_exit_t exit;
  int ended;
  int pid;

  selftest_check(size > 64U * 1024U &&
                     selftest_mkdirs(GEMOS_FILETEST_SUBDIR) &&
                     gemfs_write(GEMOS_FILETEST_PATH,
                                 _binary_filetest_elf_start, size, 0,
                                 0) == (int)size,
                 "fs: the kernel wrote FILETEST.ELF (over 64 KB) to /fstest");
  pid = process_spawn_user_with_arg(GEMOS_FILETEST_PATH, GEMOS_FILETEST_BIG);
  ended = pid >= 0 && selftest_wait_exit(pid, &exit);
  selftest_begin(ended && !exit.faulted && exit.exit_code == GEMOS_FILETEST_OK,
                 "fs: FILETEST.ELF started from GemFS ");
  if (pid < 0) {
    serial_print("did not start\n");
  } else if (!ended) {
    serial_print("did not end\n");
    process_kill_pid((uint32_t)pid, -1);
  } else if (exit.faulted) {
    serial_print("faulted with vector ");
    serial_print_dec(exit.vector);
    serial_print("\n");
  } else if (exit.exit_code >= 0 &&
             (uint32_t)exit.exit_code <
                 sizeof(filetest_steps) / sizeof(filetest_steps[0])) {
    serial_print(filetest_steps[exit.exit_code]);
    serial_print("\n");
  } else {
    serial_print("exited with code ");
    serial_print_dec((uint32_t)exit.exit_code);
    serial_print("\n");
  }

  selftest_check(selftest_file_is("UTERM.ELF", _binary_uterm_image_bin_start,
                                  uterm_size) &&
                     gemfs_stat("UTERM.ELF", &stat) == GEMFS_OK &&
                     (stat.flags & GEMFS_FLAG_SYSTEM),
                 "fs: UTERM.ELF is unchanged after the process tried to "
                 "overwrite it");
  selftest_check(gemfs_stat("uterm.elf", &stat) == GEMFS_ERR_NOENT &&
                     gemfs_stat("/fstest/NEW.ELF", &stat) == GEMFS_ERR_NOENT,
                 "fs: the refused writes created no files");
  selftest_check(selftest_file_is(GEMOS_FILETEST_BIG, NULL,
                                  GEMOS_FILETEST_SIZE),
                 "fs: " GEMOS_FILETEST_BIG " written by FILETEST.ELF reads "
                 "back in the kernel");
}

/* The loader takes the copy in the kernel image when it rejects the one on
 * GemFS, also for "/USRSMOKE.ELF" (the File Explorer passes paths). The
 * test damages USRSMOKE.ELF on GemFS and then puts it back as it was:
 * the same bytes, flags and version, so the next boot leaves it alone. */
static void selftest_fs_fallback(void) {
  uint32_t size =
      (uint32_t)(_binary_usrsmoke_elf_end - _binary_usrsmoke_elf_start);
  uint8_t junk[64];
  gemfs_stat_t stat;
  selftest_exit_t exit;
  int damaged;
  int ended = 0;
  int pid;

  memset(junk, 0xA5, sizeof(junk)); /* no ELF header */
  memset(&exit, 0, sizeof(exit));
  damaged = selftest_file_is("/USRSMOKE.ELF", _binary_usrsmoke_elf_start,
                             size) &&
            gemfs_stat("/USRSMOKE.ELF", &stat) == GEMFS_OK &&
            gemfs_write("/USRSMOKE.ELF", junk, sizeof(junk), stat.flags,
                        stat.version) == (int)sizeof(junk);
  if (!selftest_check(damaged, "process: USRSMOKE.ELF damaged on GemFS for "
                               "the fallback test")) {
    return;
  }
  pid = process_spawn_user_from_file("/USRSMOKE.ELF");
  ended = pid >= 0 && selftest_wait_exit(pid, &exit);
  selftest_check(ended && !exit.faulted &&
                     exit.exit_code == 42, /* userland/usrsmoke.S */
                 "process: /USRSMOKE.ELF, rejected on GemFS, runs from the "
                 "kernel image");
  selftest_check(gemfs_write("/USRSMOKE.ELF", _binary_usrsmoke_elf_start,
                             size, stat.flags, stat.version) == (int)size &&
                     selftest_file_is("/USRSMOKE.ELF",
                                      _binary_usrsmoke_elf_start, size),
                 "process: USRSMOKE.ELF put back on GemFS");
}

/* -- long file syscalls --------------------------------------------------- */

/* Every sector written takes this much longer while LONGIO.ELF runs: a
 * 128 KB write then takes over half a second. */
#define LONGIO_DELAY_MS 2U
#define LONGIO_DISK_MS (GEMOS_LONGIO_SIZE / 512U * LONGIO_DELAY_MS)
#define EXPLORER_PROBE_FILE "Explorer selftest.txt"

static volatile uint32_t gui_iterations;
/* Ask the GUI to queue a disk operation during a long write. */
static volatile int gui_probe;  /* 1: asked, 2: queued, 3: done */
static int gui_probe_result;
static int gui_probe_waited;
static uint32_t gui_probe_iterations;
static uint32_t gui_probe_before;

static void selftest_gui_disk_read(const void *unused) {
  (void)unused;
  gemfs_stat_t stat;
  uint32_t generation = gemfs_generation();
  gui_probe_result = gemfs_stat(GEMOS_LONGIO_FILE_A, &stat);
  gui_probe_waited = gemfs_generation() != generation;
  gui_probe_iterations = gui_iterations - gui_probe_before;
  gui_probe = 3;
}

/* The window is opened and closed on the GUI task, the same way as a
 * user opening Explorer from the Apps menu. */
static volatile enum {
  EXPLORER_PROBE_IDLE,
  EXPLORER_PROBE_OPEN,
  EXPLORER_PROBE_WAIT,
} explorer_probe;
static volatile int explorer_probe_pid;
static uint32_t explorer_probe_generation;
static uint32_t explorer_probe_iterations;
static volatile bool explorer_probe_listed;

static void selftest_explorer_iteration(void) {
  switch (explorer_probe) {
  case EXPLORER_PROBE_OPEN:
    explorer_probe_pid = explorer_launch();
    explorer_probe = EXPLORER_PROBE_WAIT;
    break;
  case EXPLORER_PROBE_WAIT: {
    int pid = explorer_probe_pid;
    int task = pid > 0 ? process_task_id((uint32_t)pid) : -1;
    if (gemfs_generation() == explorer_probe_generation && task >= 0 &&
        scheduler_task_in_kernel((uint32_t)task)) {
      explorer_probe_iterations++;
    }
    if (pid > 0 && gemfs_generation() != explorer_probe_generation &&
        console_test_contains((uint32_t)pid, EXPLORER_PROBE_FILE)) {
      explorer_probe_listed = true;
    }
    break;
  }
  case EXPLORER_PROBE_IDLE:
    break;
  }
}

void selftest_gui_iteration(void) {
  gui_iterations++;
  selftest_explorer_iteration();
  if (gui_probe == 1) {
    gui_probe_before = gui_iterations;
    gui_probe_waited = 0;
    gui_probe_iterations = 0;
    gui_probe = 2;
    if (!disk_work_submit(selftest_gui_disk_read, NULL, 0)) {
      gui_probe_result = GEMFS_ERR_IO;
      gui_probe = 3;
    }
  }
}

static int selftest_spawn_longio(uint32_t test_number, int *task) {
  int pid = selftest_spawn("LONGIO.ELF", _binary_longio_elf_start,
                           _binary_longio_elf_end, test_number);

  *task = pid >= 0 ? process_task_id((uint32_t)pid) : -1;
  return *task >= 0 ? pid : -1;
}

/* Wait until the process gives up the CPU inside a syscall. */
static int selftest_wait_in_kernel(int pid, int task) {
  uint64_t deadline = timer_get_ticks() + SELFTEST_WAIT_MS;
  selftest_exit_t exit;

  while (!selftest_find_exit(pid, &exit) && timer_get_ticks() < deadline) {
    if (scheduler_task_in_kernel((uint32_t)task)) {
      return 1;
    }
    selftest_sleep(1);
  }
  return 0;
}

static int selftest_pattern_source(void *ctx, uint32_t offset, void *dst,
                                   uint32_t len) {
  uint32_t pattern = *(const uint32_t *)ctx;
  uint8_t *out = (uint8_t *)dst;

  for (uint32_t i = 0; i < len; ++i) {
    out[i] = (uint8_t)GEMOS_LONGIO_BYTE(offset + i, pattern);
  }
  return 0;
}

static int selftest_has_pattern(const char *path, uint32_t pattern) {
  static uint8_t chunk[GEMFS_BLOCK_SIZE];
  gemfs_stat_t stat;

  if (gemfs_stat(path, &stat) != GEMFS_OK || stat.type != GEMFS_TYPE_FILE ||
      stat.size != GEMOS_LONGIO_SIZE) {
    return 0;
  }
  for (uint32_t offset = 0; offset < stat.size; offset += GEMFS_BLOCK_SIZE) {
    if (gemfs_read(stat.inode, offset, chunk, GEMFS_BLOCK_SIZE) !=
        (int)GEMFS_BLOCK_SIZE) {
      return 0;
    }
    for (uint32_t i = 0; i < GEMFS_BLOCK_SIZE; ++i) {
      if (chunk[i] != (uint8_t)GEMOS_LONGIO_BYTE(offset + i, pattern)) {
        return 0;
      }
    }
  }
  return 1;
}

static void selftest_print_exit(int pid, int ended, const selftest_exit_t *exit) {
  if (pid < 0) {
    serial_print("did not start");
  } else if (!ended) {
    serial_print("did not end");
    process_kill_pid((uint32_t)pid, -1);
  } else if (exit->faulted) {
    serial_print("faulted with vector ");
    serial_print_dec(exit->vector);
  } else {
    serial_print("exit code ");
    if (exit->exit_code < 0) {
      serial_print("-");
      serial_print_dec((uint32_t)-exit->exit_code);
    } else {
      serial_print_dec((uint32_t)exit->exit_code);
    }
  }
}

/* One write made slow: the clock, this task and the GUI loop go on. */
static void selftest_longio_timed(void) {
  uint32_t inside = 0;
  uint32_t gui_first = 0;
  uint32_t gui_last = 0;
  uint64_t deadline = timer_get_ticks() + SELFTEST_WAIT_MS;
  selftest_exit_t exit;
  int ended = 0;
  int task;
  int pid = selftest_spawn_longio(GEMOS_LONGIO_TIMED, &task);

  while (pid >= 0 && !(ended = selftest_find_exit(pid, &exit)) &&
         timer_get_ticks() < deadline) {
    if (scheduler_task_in_kernel((uint32_t)task)) {
      if (inside++ == 0) {
        gui_first = gui_iterations;
      }
      gui_last = gui_iterations;
    }
    selftest_sleep(2);
  }

  selftest_begin(ended && !exit.faulted &&
                     exit.exit_code >= (int32_t)(LONGIO_DISK_MS * 8U / 10U),
                 "longio: the clock goes on during a long write syscall (");
  selftest_print_exit(pid, ended, &exit);
  serial_print(": ms the 128 KB write took, the disk alone at least ");
  serial_print_dec(LONGIO_DISK_MS);
  serial_print(")\n");
  selftest_begin(inside >= 10, "longio: other tasks run while a process is "
                               "in a long write syscall (this one ");
  serial_print_dec(inside);
  serial_print(" times)\n");
  selftest_begin(gui_last - gui_first >= 5,
                 "longio: the GUI loop runs during a long write syscall (");
  serial_print_dec(gui_last - gui_first);
  serial_print(" iterations)\n");
}

/* A writer, a reader of the same file and another writer at once */
static void selftest_longio_together(void) {
  static const uint32_t tests[3] = {GEMOS_LONGIO_WRITER, GEMOS_LONGIO_READER,
                                    GEMOS_LONGIO_OTHER};
  selftest_exit_t exits_seen[3];
  int ended[3];
  int pids[3];
  int task;

  for (int i = 0; i < 3; ++i) {
    pids[i] = selftest_spawn_longio(tests[i], &task);
  }
  for (int i = 0; i < 3; ++i) {
    ended[i] = pids[i] >= 0 && selftest_wait_exit(pids[i], &exits_seen[i]);
  }
  for (int i = 0; i < 3; ++i) {
    static const char *const what[3] = {
        "longio: a process writes a.bin four times (",
        "longio: another one reads it meanwhile, every read one whole "
        "version (",
        "longio: a third one writes and reads b.bin meanwhile ("};

    selftest_begin(ended[i] && !exits_seen[i].faulted &&
                       exits_seen[i].exit_code == GEMOS_LONGIO_OK,
                   what[i]);
    selftest_print_exit(pids[i], ended[i], &exits_seen[i]);
    serial_print(")\n");
  }
  selftest_check(selftest_has_pattern(GEMOS_LONGIO_FILE_A, 5) &&
                     selftest_has_pattern(GEMOS_LONGIO_FILE_B, 6),
                 "longio: a.bin and b.bin hold the last versions written");
}

/* A process killed half way through a long write */
static void selftest_longio_kill(void) {
  uint32_t old = 7;
  gemfs_usage_t before;
  gemfs_usage_t after;
  selftest_exit_t exit;
  uint64_t killed_at = 0;
  uint32_t took = 0;
  int inside = 0;
  int killed = 0;
  int ended = 0;
  int task;
  int pid;

  if (!selftest_check(gemfs_write_from(GEMOS_LONGIO_FILE_C,
                                       GEMOS_LONGIO_SIZE,
                                       selftest_pattern_source, &old, 0,
                                       0) == (int)GEMOS_LONGIO_SIZE,
                      "longio: the kernel wrote c.bin")) {
    return;
  }
  (void)gemfs_usage(&before);
  pid = selftest_spawn_longio(GEMOS_LONGIO_VICTIM, &task);
  if (pid >= 0 && selftest_wait_in_kernel(pid, task)) {
    selftest_sleep(100); /* a few blocks into the write */
    inside = scheduler_task_in_kernel((uint32_t)task);
    killed = process_kill_pid((uint32_t)pid, -1);
    killed_at = timer_get_ticks();
    ended = selftest_wait_exit(pid, &exit);
    took = (uint32_t)(timer_get_ticks() - killed_at);
  } else if (pid >= 0) {
    ended = selftest_wait_exit(pid, &exit);
  }
  (void)gemfs_usage(&after);

  selftest_begin(inside && killed && ended && !exit.faulted &&
                     exit.exit_code == -1 && took < 500U,
                 "longio: a process killed in the middle of a long write "
                 "ends at the next block (");
  selftest_print_exit(pid, ended, &exit);
  serial_print(", ");
  serial_print_dec(took);
  serial_print(" ms after the kill)\n");
  selftest_check(selftest_has_pattern(GEMOS_LONGIO_FILE_C, old) &&
                     after.free_blocks == before.free_blocks &&
                     after.free_inodes == before.free_inodes,
                 "longio: the file keeps its old contents and no block or "
                 "inode is lost");
}

/* A request from the GUI waits for GemFS without blocking its loop. */
static void selftest_longio_gui(void) {
  int busy = selftest_spawn("FPUCHECK.ELF", _binary_fpucheck_elf_start,
                            _binary_fpucheck_elf_end, 1);
  selftest_exit_t exit;
  int attempt;

  gui_probe = 0;
  for (attempt = 1; attempt <= 3; ++attempt) {
    uint64_t deadline;
    int task;
    int pid = selftest_spawn_longio(GEMOS_LONGIO_TIMED, &task);

    if (pid >= 0 && selftest_wait_in_kernel(pid, task)) {
      gui_probe = 1;
      deadline = timer_get_ticks() + SELFTEST_WAIT_MS;
      while (gui_probe != 3 && timer_get_ticks() < deadline) {
        selftest_sleep(2);
      }
    }
    if (pid >= 0 && !selftest_wait_exit(pid, &exit)) {
      process_kill_pid((uint32_t)pid, -1);
    }
    /* the write can end before the GUI task gets to it: try again */
    if (gui_probe != 3 || gui_probe_waited) {
      break;
    }
    gui_probe = 0;
  }

  selftest_begin(gui_probe == 3 && gui_probe_result == GEMFS_OK &&
                     gui_probe_waited,
                 "longio: background request from GUI waits for a long write (attempt ");
  serial_print_dec((uint32_t)(attempt > 3 ? 3 : attempt));
  serial_print(")\n");
  selftest_begin(gui_probe == 3 && gui_probe_iterations > 2,
                 "longio: GUI loop stays responsive while its request waits (");
  serial_print_dec(gui_probe_iterations);
  serial_print(" iterations)\n");
  gui_probe = 0;
  if (busy >= 0) {
    (void)selftest_wait_exit(busy, &exit);
  }
}

static void selftest_explorer_panic(void) {
  int pid = explorer_probe_pid;
  selftest_exit_t exit;
  gemos_console_event_t panic_event = {GEMOS_WINDOW_MENU_ACTION, 0xffffffffU, 0, 0};
  bool panicked = pid > 0 && console_test_event((uint32_t)pid, panic_event) &&
                  selftest_wait_exit(pid, &exit) && !exit.faulted && exit.exit_code == 101;
  if (!selftest_check(panicked, "explorer: a Rust panic ends only its process")) {
    if (pid > 0) process_kill_pid((uint32_t)pid, -1);
    return;
  }

  explorer_probe_pid = 0;
  explorer_probe = EXPLORER_PROBE_OPEN;
  scheduler_wake(TASK_GUI);
  uint64_t deadline = timer_get_ticks() + SELFTEST_WAIT_MS;
  while (timer_get_ticks() < deadline) {
    pid = explorer_probe_pid;
    if (pid < 0 || (pid > 0 && console_test_contains((uint32_t)pid, EXPLORER_PROBE_FILE))) {
      break;
    }
    selftest_sleep(2);
  }
  explorer_probe = EXPLORER_PROBE_IDLE;
  bool reopened = pid > 0 && console_test_contains((uint32_t)pid, EXPLORER_PROBE_FILE);
  gemos_console_event_t close = {GEMOS_CONSOLE_EVENT_CLOSE_REQUEST, 0, 0, 0};
  bool closed = reopened && console_test_event((uint32_t)pid, close) &&
                selftest_wait_exit(pid, &exit) && !exit.faulted && exit.exit_code == 0;
  selftest_check(closed, "explorer: the desktop reopens and closes Explorer after a panic");
  if (!closed && pid > 0) process_kill_pid((uint32_t)pid, -1);
}

static void selftest_longio_explorer(void) {
  const char *path = GEMOS_HOME_PATH "/" EXPLORER_PROBE_FILE;
  const char marker = 'x';
  if (!selftest_check(gemfs_write(path, &marker, 1, 0, 0) == 1,
                      "explorer: a test file is available in Home")) {
    return;
  }
  selftest_exit_t exit;
  int task;
  int pid = selftest_spawn_longio(GEMOS_LONGIO_TIMED, &task);
  bool writing = pid >= 0 && selftest_wait_in_kernel(pid, task);

  explorer_probe_iterations = 0;
  explorer_probe_listed = false;
  explorer_probe_pid = 0;
  if (writing) {
    uint64_t deadline = timer_get_ticks() + SELFTEST_WAIT_MS;

    explorer_probe_generation = gemfs_generation();
    explorer_probe = EXPLORER_PROBE_OPEN;
    scheduler_wake(TASK_GUI);
    while (!explorer_probe_listed && timer_get_ticks() < deadline) {
      selftest_sleep(2);
    }
    explorer_probe = EXPLORER_PROBE_IDLE;
  }

  selftest_check(writing && explorer_probe_iterations >= 2,
                 "explorer: GUI runs while a folder read waits for a write");
  bool finished = pid >= 0 && selftest_wait_exit(pid, &exit);
  selftest_check(explorer_probe_listed && finished && !exit.faulted &&
                     exit.exit_code > 0,
                 "explorer: shows the current folder after the write");
  if (pid >= 0 && !finished) {
    process_kill_pid((uint32_t)pid, -1);
  }
  selftest_explorer_panic();
  selftest_check(gemfs_delete(path) == GEMFS_OK,
                 "explorer: the Home test file was removed");
}

static void selftest_longio(void) {
  (void)gemfs_delete(GEMOS_LONGIO_DIR); /* left over from a failed run */
  if (!selftest_check(gemfs_mkdir(GEMOS_LONGIO_DIR) == GEMFS_OK,
                      "longio: " GEMOS_LONGIO_DIR " created")) {
    return;
  }
  ata_set_selftest_delay(LONGIO_DELAY_MS);
  selftest_longio_timed();
  selftest_longio_together();
  selftest_longio_kill();
  selftest_longio_gui();
  selftest_longio_explorer();
  ata_set_selftest_delay(0);

  kernel_selftest_arm_render();
  uint64_t deadline = timer_get_ticks() + SELFTEST_WAIT_MS;
  while (!kernel_selftest_render_cancelled() && timer_get_ticks() < deadline) {
    selftest_sleep(2);
  }
  selftest_check(kernel_selftest_render_cancelled(),
                 "render: full invalidation discards the remaining bands of a partial frame");
  (void)gemfs_delete(GEMOS_LONGIO_DIR);
}

static void selftest_fs(void) {
  if (!selftest_check(gemfs_available(), "fs: a GemFS disk is mounted")) {
    return;
  }
  selftest_fs_persist(); /* before FILETEST.ELF writes its files again */
  selftest_fs_api();
  selftest_fs_big();
  selftest_fs_write_gate();
  selftest_fs_filetest();
  selftest_fs_fallback();
  selftest_longio();
}

/* -- exceptions in Ring 3 ---------------------------------------------------- */

typedef struct {
  uint32_t number;
  uint32_t vector;
  const char *name;
} selftest_fault_t;

static const selftest_fault_t faults[] = {
    {GEMOS_FAULT_DIVIDE, 0, "#DE div by zero"},
    {GEMOS_FAULT_DEBUG, 1, "#DB single step"},
    {GEMOS_FAULT_BREAKPOINT, 3, "#BP int3"},
    {GEMOS_FAULT_OVERFLOW, 4, "#OF into"},
    {GEMOS_FAULT_BOUND, 5, "#BR bound"},
    {GEMOS_FAULT_INVALID_OPCODE, 6, "#UD ud2"},
    {GEMOS_FAULT_INVALID_TSS, 10, "#TS iret with EFLAGS.NT"},
    {GEMOS_FAULT_NOT_PRESENT, 11, "#NP DS loaded with a not-present segment"},
    {GEMOS_FAULT_STACK_SEGMENT, 12, "#SS SS loaded with a not-present segment"},
    {GEMOS_FAULT_GP_PRIVILEGED, 13, "#GP cli"},
    {GEMOS_FAULT_GP_KERNEL_GATE, 13, "#GP int 0x81 (kernel-only gate)"},
    {GEMOS_FAULT_PF_CODE_WRITE, 14, "#PF write to the program's code"},
    {GEMOS_FAULT_PF_KERNEL_READ, 14, "#PF read of kernel memory"},
    {GEMOS_FAULT_PF_KERNEL_JUMP, 14, "#PF call into kernel code"},
    {GEMOS_FAULT_PF_STACK, 14, "#PF user stack overflow"},
    {GEMOS_FAULT_X87, 16, "#MF unmasked x87 divide by zero"},
    {GEMOS_FAULT_SIMD, 19, "#XM unmasked SSE divide by zero"},
};

_Static_assert(sizeof(faults) / sizeof(faults[0]) == GEMOS_FAULT_COUNT,
               "one test per FAULTS.ELF test number");

static void selftest_faults(void) {
  for (uint32_t i = 0; i < GEMOS_FAULT_COUNT; ++i) {
    const selftest_fault_t *fault = &faults[i];
    selftest_exit_t exit;
    int pid = selftest_spawn("FAULTS.ELF", _binary_faults_elf_start,
                             _binary_faults_elf_end, fault->number);
    int ended = pid >= 0 && selftest_wait_exit(pid, &exit);

    if (ended && !exit.faulted &&
        exit.exit_code == GEMOS_SELFTEST_NOT_RAISED) {
      /* not a check: the CPU cannot raise it, so the kernel never sees it */
      skipped++;
      serial_print("[SELFTEST] SKIP fault ");
      serial_print(fault->name);
      serial_print(": this CPU flags it but does not raise it\n");
      continue;
    }
    selftest_begin(ended && exit.faulted && exit.vector == fault->vector,
                   "fault ");
    serial_print(fault->name);
    if (pid < 0) {
      serial_print(": the program did not start\n");
      continue;
    }
    serial_print(": PID ");
    serial_print_dec((uint32_t)pid);
    if (!ended) {
      serial_print(" still running after 10 s\n");
      process_kill_pid((uint32_t)pid, -1);
    } else if (exit.faulted) {
      serial_print(" ended by vector ");
      serial_print_dec(exit.vector);
      serial_print("\n");
    } else {
      serial_print(" exited with code ");
      serial_print_dec((uint32_t)exit.exit_code);
      serial_print(", no exception\n");
    }
  }
}

/* -- FPU state -------------------------------------------------------------- */

/* This task loads pi with round-toward-zero and gives up the CPU many
 * times while the FPUCHECK copies and the GUI use the FPU. */
static int selftest_fpu_kernel_task(void) {
  static const uint16_t control_word = 0x0F7F;
  uint8_t before[10], after[10];
  uint16_t control_after;
  uint32_t rounds = 200;

  __asm__ volatile("fninit\n\t"
                   "fldcw %[cw]\n\t"
                   "fldpi\n\t"
                   "fld %%st(0)\n\t"
                   "fstpt %[before]\n\t"
                   "1:\n\t"
                   "int $0x81\n\t" /* scheduler_yield() */
                   "dec %[rounds]\n\t"
                   "jnz 1b\n\t"
                   "fstpt %[after]\n\t"
                   "fnstcw %[cw_after]\n\t"
                   "fninit\n\t"
                   : [before] "=m"(before), [after] "=m"(after),
                     [cw_after] "=m"(control_after), [rounds] "+r"(rounds)
                   : [cw] "m"(control_word)
                   : "memory", "cc");
  return memcmp(before, after, sizeof(before)) == 0 &&
         control_after == control_word;
}

static void selftest_fpu_result(int pid, const char *what) {
  selftest_exit_t exit;
  int ended = pid >= 0 && selftest_wait_exit(pid, &exit);

  selftest_begin(ended && !exit.faulted && exit.exit_code == GEMOS_FPUCHECK_OK,
                 what);
  if (!ended) {
    serial_print(": did not end\n");
  } else if (exit.faulted) {
    serial_print(": faulted with vector ");
    serial_print_dec(exit.vector);
    serial_print("\n");
  } else if (exit.exit_code == GEMOS_FPUCHECK_X87_CHANGED) {
    serial_print(": x87 registers changed\n");
  } else if (exit.exit_code == GEMOS_FPUCHECK_SSE_CHANGED) {
    serial_print(": SSE registers changed\n");
  } else {
    serial_print("\n");
  }
}

/* -- kernel stack overflow -------------------------------------------------- */

static __attribute__((noinline)) uint32_t
selftest_recurse(volatile uint32_t *depth) {
  volatile uint8_t frame[256];

  frame[0] = (uint8_t)*depth;
  *depth += 1;
  if (*depth > 1000000U) { /* never: the stack is 16 KB */
    return frame[0];
  }
  return selftest_recurse(depth) + frame[0];
}

/* -- the task --------------------------------------------------------------- */

static void selftest_main(void) {
  volatile uint32_t depth = 0;
  int fpu_a, fpu_b;

  serial_print("[SELFTEST] Start\n");
  selftest_clock();
  selftest_heap();
  selftest_pool();
  selftest_text_clip();
  selftest_elf();
  selftest_memory();
  selftest_fs();

  fpu_a = selftest_spawn("FPUCHECK.ELF", _binary_fpucheck_elf_start,
                         _binary_fpucheck_elf_end, 1);
  fpu_b = selftest_spawn("FPUCHECK.ELF", _binary_fpucheck_elf_start,
                         _binary_fpucheck_elf_end, 2);
  selftest_check(selftest_fpu_kernel_task(),
                 "fpu: a kernel task keeps its x87 registers across 200 "
                 "task switches");
  selftest_faults();
  selftest_fpu_result(fpu_a, "fpu: FPUCHECK.ELF set 1 kept its x87 and SSE "
                             "registers for 3 s, through all faults");
  selftest_fpu_result(fpu_b, "fpu: FPUCHECK.ELF set 2 kept its x87 and SSE "
                             "registers for 3 s, through all faults");

  kstack_log_high_water();
  serial_print(failures == 0 ? "[SELFTEST] RESULT: PASS (" :
                               "[SELFTEST] RESULT: FAIL (");
  if (failures != 0) {
    serial_print_dec(failures);
    serial_print(" of ");
  }
  serial_print_dec(checks);
  serial_print(" checks");
  if (skipped != 0) {
    serial_print(", ");
    serial_print_dec(skipped);
    serial_print(" skipped");
  }
  serial_print(")\n");

  selftest_sleep(1000);
  serial_print("[SELFTEST] Overflowing the kernel stack on purpose: expect a "
               "double fault\n");
  selftest_recurse(&depth);
  serial_print("[SELFTEST] FAIL the kernel stack overflow went unnoticed\n");
  for (;;) {
    selftest_sleep(1000);
  }
}

void selftest_start(void) {
  int slot = kstack_alloc();

  if (slot < 0 || task_create_kernel(selftest_main, kstack_top(slot)) < 0) {
    serial_print("[SELFTEST] FAIL cannot start the self-test task\n");
  }
}
