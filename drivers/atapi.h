#ifndef ATAPI_H
#define ATAPI_H

#include <stdint.h>

/*
 * ATAPI CD drives on the IDE channels (the CD-ROM of a laptop such as the
 * Toshiba Satellite 2060CDS, QEMU's -cdrom), read only, PIO. ata_init()
 * finds them: a position that answers IDENTIFY with the ATAPI signature
 * gets IDENTIFY PACKET DEVICE, and CD-ROM drives are kept here.
 *
 * Commands are SCSI packets: TEST UNIT READY and REQUEST SENSE to wait
 * for a disc, READ CAPACITY, READ(10) in 2048-byte sectors, START STOP
 * UNIT to eject. Every wait polls the drive with a time limit; between
 * commands the CPU goes to other tasks (scheduler_preempt_point), never in
 * the middle of one, so a hard disk on the same channel is never sent a
 * command while the CD drive is busy.
 *
 * Only process context (a syscall) may use it, one caller at a time:
 *
 *   atapi_begin(drive)  wait until the disc in the drive is ready
 *   atapi_read()        any sectors, as often as needed
 *   atapi_end()         for the next caller
 *
 * A disc changed in between makes atapi_read() fail (ATAPI_ERR_CHANGED).
 */

#define ATAPI_SECTOR_SIZE 2048U
#define ATAPI_MAX_DRIVES 4

enum {
  ATAPI_OK = 0,
  ATAPI_ERR_NO_DRIVE = -40, /* no CD drive with that number */
  ATAPI_ERR_NO_DISC = -41,  /* the drive is empty (or its tray is open) */
  ATAPI_ERR_IO = -42,       /* the drive reported an error */
  ATAPI_ERR_TIMEOUT = -43,  /* the drive did not answer, or the disc did
                               not become ready */
  ATAPI_ERR_BUSY = -44,     /* another caller is between begin and end */
  ATAPI_ERR_RANGE = -45,    /* a sector past the end of the disc */
  ATAPI_ERR_STOPPED = -46,  /* the calling process is being killed */
  ATAPI_ERR_CHANGED = -47,  /* the disc was changed since atapi_begin */
};

/* CD drives found by ata_init(), 0..count-1 */
int atapi_drive_count(void);
const char *atapi_model(int drive);
const char *atapi_position(int drive); /* "secondary master" */

int atapi_begin(int drive); /* on an error it has ended by itself */
int atapi_read(uint32_t lba, uint32_t count, void *buf);
void atapi_end(void);

/* Open the tray of a drive (not between begin and end). */
int atapi_eject(int drive);

/* Short English description of an ATAPI_ERR_* code, for logs. */
const char *atapi_error(int error);

#endif
