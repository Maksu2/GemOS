#include "copy_job.h"

#include "disk_work.h"
#include "gemfs.h"
#include "usb_files.h"
#include "../scheduler.h"
#include <gemos/syscall_abi.h>
#include <string.h>

#define COPY_SLOTS 4

typedef struct {
  uint32_t owner;
  char source[GEMFS_PATH_MAX], target[GEMFS_PATH_MAX];
  gemos_usb_ref_t usb_ref;
  int usb, done, cancel, abandoned, status, gemfs_status;
} copy_job_t;

static copy_job_t jobs[COPY_SLOTS];
static copy_job_t *active;
static uint32_t worker_task;

static copy_job_t *find_job(uint32_t owner) {
  for (unsigned i = 0; i < COPY_SLOTS; ++i) {
    if (jobs[i].owner == owner) return &jobs[i];
  }
  return NULL;
}

static void run_copy(const void *data) {
  copy_job_t *job;
  memcpy(&job, data, sizeof(job));
  worker_task = scheduler_current_task();
  active = job;
  if (job->cancel) {
    job->status = GEMOS_ERR_CANCELLED;
  } else {
    int result = job->usb ? usb_files_copy(&job->usb_ref, job->target) :
                           gemfs_copy_user(job->source, job->target);
    if (result != 0 && job->cancel) {
      job->status = GEMOS_ERR_CANCELLED;
    } else {
      job->status = result;
      job->gemfs_status = !job->usb;
    }
  }
  active = NULL;
  job->done = 1;
  if (job->abandoned) job->owner = 0;
}

int copy_job_start(const char *source, const gemos_usb_ref_t *usb, const char *target) {
  uint32_t pid = (uint32_t)scheduler_get_current_pid();
  if (find_job(pid)) return GEMOS_ERR_BUSY;
  copy_job_t *job = find_job(0);
  if (!job) return GEMOS_ERR_BUSY;
  *job = (copy_job_t){.owner = pid, .usb = usb != NULL};
  if (usb) job->usb_ref = *usb;
  else strcpy(job->source, source);
  strcpy(job->target, target);
  if (!disk_work_submit(run_copy, &job, sizeof(job))) {
    job->owner = 0;
    return GEMOS_ERR_BUSY;
  }
  return GEMOS_OK;
}

int copy_job_poll(int *status, int *gemfs_status) {
  copy_job_t *job = find_job((uint32_t)scheduler_get_current_pid());
  if (!job) return GEMOS_ERR_NOENT;
  if (!job->done) return 1;
  *status = job->status;
  *gemfs_status = job->gemfs_status;
  job->owner = 0;
  return GEMOS_OK;
}

int copy_job_cancel(void) {
  copy_job_t *job = find_job((uint32_t)scheduler_get_current_pid());
  if (!job) return GEMOS_ERR_NOENT;
  if (!job->done) job->cancel = 1;
  return GEMOS_OK;
}

int copy_job_cancelled(void) {
  return active && scheduler_current_task() == worker_task && active->cancel;
}

void copy_job_abandon(uint32_t pid) {
  copy_job_t *job = find_job(pid);
  if (!job) return;
  if (job->done) {
    job->owner = 0;
  } else {
    job->cancel = 1;
    job->abandoned = 1;
  }
}
