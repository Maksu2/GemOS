#include "boot_log.h"
#include "../drivers/serial.h"
#include "fs/gemfs.h"
#include "fs/disk_work.h"
#include <stdbool.h>
#include <string.h>

#define BOOT_LOG_PATH "/Boot log.txt"
#define BOOT_LOG_BYTES (16U * 1024U)

static const char truncated[] = "\n[BOOTLOG] Truncated at 16 KiB\n";
static char bytes[BOOT_LOG_BYTES];
static uint32_t length;
static bool capturing = true;
static bool overflow;

void boot_log_putc(char c) {
  if (!capturing || c == '\r') {
    return;
  }
  if (length >= sizeof(bytes) - sizeof(truncated)) {
    overflow = true;
    return;
  }
  bytes[length++] = c;
}

static void save_log(const void *unused) {
  (void)unused;
  uint32_t total, free;
  if (!gemfs_space(&total, &free)) {
    serial_print("[BOOTLOG] No mounted GemFS; skipped\n");
    return;
  }
  if (!gemfs_boot_verified()) {
    serial_print("[BOOTLOG] GemFS check incomplete; skipped\n");
    return;
  }
  if (free < ((length + GEMFS_BLOCK_SIZE - 1) / GEMFS_BLOCK_SIZE) * 4U) {
    serial_print("[BOOTLOG] GemFS full; skipped\n");
    return;
  }
  int result = gemfs_write(BOOT_LOG_PATH, bytes, length, GEMFS_FLAG_SYSTEM, 0);
  if (result == (int)length) {
    serial_print("[BOOTLOG] Saved /Boot log.txt\n");
  } else {
    serial_print("[BOOTLOG] Save skipped: ");
    serial_print(gemfs_error(result));
    serial_print("\n");
  }
}

void boot_log_finish(void) {
  if (!capturing) return;
  capturing = false;
  if (overflow) {
    memcpy(bytes + length, truncated, sizeof(truncated) - 1);
    length += sizeof(truncated) - 1;
  }
  if (!disk_work_submit(save_log, NULL, 0)) {
    serial_print("[BOOTLOG] Background queue unavailable; skipped\n");
  }
}
