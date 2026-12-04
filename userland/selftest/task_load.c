/* Load for the QEMU Task Manager test, installed on its disposable disk only. */
#include <gemos/user_api.h>

#define LOG(message) gemos_debug_write(message "\n", sizeof(message))
#define EXTRA_RAM (8U * 1024U * 1024U)
#define TRANSFER (512U * 1024U)

static uint32_t ticks(void) { return (uint32_t)gemos_ticks_ms(); }

static void spin(uint32_t span) {
  uint32_t start = ticks();
  do {
    for (unsigned i = 0; i < 256; ++i) __asm__ volatile("" : : : "memory");
  } while (ticks() - start < span);
}

static void sleep_for(int32_t handle, uint32_t span) {
  gemos_console_event_t event;
  uint32_t start = ticks();
  uint32_t elapsed = 0;
  while (elapsed < span) {
    if (gemos_console_wait_event(handle, &event, span - elapsed) < 0) gemos_exit(2);
    elapsed = ticks() - start;
  }
}

int main(void) {
  int32_t handle = gemos_console_open("Task load (test)", 34, 7, 0);
  if (handle < 0) return 1;
  static const char hint[] = "Press Enter to start the test.";
  gemos_console_write(handle, hint, sizeof(hint) - 1U);
  LOG("[TASKLOAD] Idle");
  gemos_console_event_t event;
  do {
    if (gemos_console_wait_event(handle, &event, UINT32_MAX) < 0) return 2;
  } while (event.type != GEMOS_CONSOLE_EVENT_KEY || event.character != GEMOS_KEY_ENTER);

  gemos_memory_t memory;
  if (gemos_memory(EXTRA_RAM, &memory) < 0 || memory.size != EXTRA_RAM) return 3;
  char *buffer = (char *)(uintptr_t)memory.base;
  LOG("[TASKLOAD] 100% CPU and 8 MiB allocated");
  spin(7000);
  LOG("[TASKLOAD] 50% CPU (200 ms on, 200 ms off)");
  for (unsigned i = 0; i < 20; ++i) {
    spin(200);
    sleep_for(handle, 200);
  }

  LOG("[TASKLOAD] Read only");
  for (unsigned i = 0; i < 24; ++i) {
    if (gemos_file_read_at("/Home/Task-read.bin", 0, buffer, TRANSFER) != TRANSFER)
      return 4;
    sleep_for(handle, 220);
  }

  LOG("[TASKLOAD] Write (first pass grows GemFS by 512 KiB)");
  for (unsigned i = 0; i < 24; ++i) {
    if (gemos_file_write("/Home/Task-written.bin", buffer, TRANSFER) != TRANSFER)
      return 5;
    sleep_for(handle, 220);
  }
  if (gemos_memory(0, &memory) < 0 || memory.size != 0) return 6;
  LOG("[TASKLOAD] Done, 8 MiB released");
  return 0;
}
