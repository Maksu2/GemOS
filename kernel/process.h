#ifndef PROCESS_H
#define PROCESS_H

#include "scheduler.h"
#include "memory/paging.h"

#include <stddef.h>
#include <stdint.h>

/* Also sizes the guarded stack pool for every task besides GUI and idle. */
#define MAX_PROCESSES (MAX_TASKS - 1)

typedef enum {
  PROC_UNUSED = 0,
  PROC_LOADING,
  PROC_READY,
  PROC_RUNNING,
  PROC_BLOCKED,
  PROC_ZOMBIE,
  PROC_FAULTED,
} process_state_t;

typedef struct process {
  uint32_t pid;
  uint32_t task_id;
  uint32_t image_pages;
  char name[56];
  int stop_protected;
  process_state_t state;
  address_space_t as;
  uintptr_t entry_eip;
  uintptr_t entry_esp; /* first ESP in Ring 3: argc, argv (crt0.S) */
  uintptr_t image_base;
  uintptr_t image_end;
  /* the heap (SYS_memory): [heap_base, heap_base + heap_size) is mapped */
  uintptr_t heap_base;
  uint32_t heap_size;
  uintptr_t user_stack_top;
  uintptr_t user_stack_bottom;
  int kernel_stack_slot; /* kstack_alloc(), -1 when none */
  uint8_t *kernel_stack_base;
  uintptr_t kernel_stack_top;
  int32_t exit_code;
  /* SYS_console_wait_event in progress: the syscall restarts until an event
   * arrives or the tick count reaches wait_deadline (0 = no timeout). */
  int waiting;
  uint64_t wait_deadline;
  uint32_t fault_vector;
  uint32_t fault_error;
  uint32_t fault_cr2;
} process_t;

typedef struct {
  uint32_t pid, user_kib, cpu_ticks;
  process_state_t state;
  int stop_protected;
  char name[56];
} process_info_t;

/* The GUI snapshots process identities, never task-table positions. */
int process_list(process_info_t entries[MAX_PROCESSES], scheduler_cpu_ticks_t *cpu);
int process_request_stop(uint32_t pid);

void process_init(void);
/* Put the programs of the kernel image on GemFS where they are missing or
 * out of date; 1 if all of them are there afterwards. */
int process_seed_userland(void);
int process_spawn_user_from_file(const char *name);
/* The same, with arg (a path of at most GEMFS_PATH_MAX - 1 bytes) as
 * argv[1]: the file the program should open. NULL for none. */
int process_spawn_user_with_arg(const char *name, const char *arg);
/* Start a program from an ELF image in memory. */
int process_spawn_user_image_with_arg(const char *name, const uint8_t *image,
                                      size_t size, const char *arg);
int process_spawn_user_image(const char *name, const uint8_t *image,
                             size_t size);
#ifdef GEMOS_SELFTEST
/* The scheduler task of a process that has not been reaped, -1 if none. */
int process_task_id(uint32_t pid);
#endif
/* 1 if the process ends: at once, or when it is inside a syscall, as soon
 * as the syscall returns (the reaper logs it then). */
int process_kill_pid(uint32_t pid, int32_t exit_code);
/* Make the process runnable if it is blocked (e.g. waiting for an event). */
void process_wake(uint32_t pid);
void process_reap_zombies(void);
/* SYS_memory for the process: the heap gets size bytes (whole pages). 0 or
 * GEMOS_ERR_TOO_BIG / GEMOS_ERR_NOMEM, the heap unchanged then. */
int process_memory_resize(process_t *process, uint32_t size);

#endif /* PROCESS_H */
