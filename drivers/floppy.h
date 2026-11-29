#ifndef FLOPPY_H
#define FLOPPY_H

#include <stdint.h>

/*
 * Floppy driver for drive A: a 1.44 MB 3.5" disk on the 82077AA-compatible
 * controller at 0x3F0 (QEMU's, so far), read only. Data comes by ISA DMA
 * (channel 2) into a buffer below 16 MB, one track at a time. IRQ 6 stays
 * masked: every wait polls the controller, with a time limit, and gives
 * the CPU to other tasks in between (scheduler_preempt_point), so the
 * desktop keeps running while the disk turns.
 *
 * Only process context (a syscall) may use it, one caller at a time:
 *
 *   floppy_begin()  motor on, recalibrate, is there a disk?
 *   floppy_read()   any sectors, as often as needed
 *   floppy_end()    motor off, for the next caller
 *
 * A disk taken out and put back in counts as a new disk at the next
 * floppy_begin(); nothing read before is kept.
 */

#define FLOPPY_SECTOR_SIZE 512U
#define FLOPPY_SECTORS 2880U /* 80 cylinders, 2 heads, 18 sectors */

enum {
  FLOPPY_OK = 0,
  FLOPPY_ERR_NO_DRIVE = -1, /* the BIOS reports no 1.44 MB drive A */
  FLOPPY_ERR_NO_DISK = -2,  /* drive A is empty */
  FLOPPY_ERR_IO = -3,       /* the controller reported an error */
  FLOPPY_ERR_TIMEOUT = -4,  /* the controller did not answer */
  FLOPPY_ERR_BUSY = -5,     /* another caller is between begin and end */
  FLOPPY_ERR_RANGE = -6,    /* a sector past the end of the disk */
  FLOPPY_ERR_STOPPED = -7,  /* the calling process is being killed */
};

int floppy_begin(void);
int floppy_read(uint32_t lba, uint32_t count, void *buf);
void floppy_end(void);

/* Short English description of a FLOPPY_ERR_* code, for logs. */
const char *floppy_error(int error);

#endif
