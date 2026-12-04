#ifndef COPY_JOB_H
#define COPY_JOB_H

#include <gemos/usb_files_abi.h>
#include <stdint.h>

int copy_job_start(const char *source, const gemos_usb_ref_t *usb, const char *target);
/* 1 while in progress, 0 with a consumed result, negative if no job. */
int copy_job_poll(int *status, int *gemfs_status);
int copy_job_cancel(void);
int copy_job_cancelled(void);
void copy_job_abandon(uint32_t pid);

#endif
