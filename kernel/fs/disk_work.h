#ifndef DISK_WORK_H
#define DISK_WORK_H

#include <stddef.h>

typedef void (*disk_work_fn)(const void *data);

/* A single kernel worker for operations that may wait on disk I/O. The
 * command and any argument bytes are copied before returning to the GUI. */
void disk_work_init(void);
int disk_work_submit(disk_work_fn run, const void *data, size_t size);

#endif
