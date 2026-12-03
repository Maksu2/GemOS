#include "disk_work.h"

#include "gemfs.h"
#include "../memory/kstack.h"
#include "../scheduler.h"
#include "../../drivers/serial.h"
#include <stdint.h>
#include <string.h>

#define WORK_CAPACITY 8U

typedef struct {
  disk_work_fn run;
  uint8_t data[GEMFS_PATH_MAX];
} work_t;

static work_t queue[WORK_CAPACITY];
static unsigned head, count;
static int worker = -1;

/* Producers and consumer run in kernel task context. No IRQ accesses the
 * queue, and switching tasks requires an explicit yield. */
static void work_loop(void) {
  for (;;) {
    if (!count) {
      scheduler_block_current(0);
      scheduler_yield();
      continue;
    }

    work_t work = queue[head];
    head = (head + 1U) % WORK_CAPACITY;
    --count;
    work.run(work.data);
    scheduler_preempt_point();
  }
}

void disk_work_init(void) {
  int slot = kstack_alloc();
  if (slot >= 0) {
    worker = task_create_kernel(work_loop, kstack_top(slot));
    if (worker < 0) kstack_free(slot);
  }
  if (worker < 0) serial_print("[DISK] Could not start background worker\n");
}

int disk_work_submit(disk_work_fn run, const void *data, size_t size) {
  if (worker < 0 || count == WORK_CAPACITY || size > sizeof(queue[0].data)) {
    serial_print("[DISK] Background queue unavailable\n");
    return 0;
  }
  work_t *work = &queue[(head + count) % WORK_CAPACITY];
  work->run = run;
  if (size) memcpy(work->data, data, size);
  ++count;
  scheduler_wake((uint32_t)worker);
  return 1;
}
