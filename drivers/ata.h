#ifndef ATA_H
#define ATA_H

#include <stdint.h>

/*
 * ATA PIO driver (LBA28). ata_init() probes the four legacy positions
 * (primary/secondary channel, master/slave) with IDENTIFY. Every wait on
 * the controller is bounded (5 s for IDENTIFY, 30 s for a read, a write or
 * a cache flush, timed with the PIT), so a missing or broken disk returns
 * an error instead of hanging the kernel.
 *
 * Every disk starts read-only. Writes to a disk are refused until
 * ata_allow_writes() is called for it, which only GemFS does, for the disk
 * it has mounted: a disk without a GemFS signature is never written.
 */

#define ATA_MAX_DEVICES 4

enum {
  ATA_OK = 0,
  ATA_ERR_NO_DEVICE = -1, /* no disk at that index */
  ATA_ERR_RANGE = -2,     /* LBA or count outside the disk */
  ATA_ERR_TIMEOUT = -3,   /* the controller stayed busy */
  ATA_ERR_DEVICE = -4,    /* the disk reported ERR or DF */
  ATA_ERR_READ_ONLY = -5, /* writes to that disk are not allowed */
};

typedef struct {
  int present;
  uint16_t io_base;   /* 0x1F0 primary, 0x170 secondary */
  uint16_t ctrl_base; /* 0x3F6 primary, 0x376 secondary */
  uint8_t slave;      /* 0 master, 1 slave */
  uint32_t sectors;   /* LBA28 capacity from IDENTIFY */
  char model[41];
} ata_device_t;

/* Probe all positions (safe to call when no disk is attached). */
void ata_init(void);

/* Device 0..ATA_MAX_DEVICES-1 (primary master, primary slave, secondary
 * master, secondary slave) or NULL if nothing answered there. */
const ata_device_t *ata_get_device(int index);

/* Read/write count (1..256) 512-byte sectors. Returns ATA_OK or an ATA_ERR_*
 * code. */
int ata_read(int index, uint32_t lba, uint32_t count, void *buf);
int ata_write(int index, uint32_t lba, uint32_t count, const void *buf);

typedef struct {
  uint32_t read_sectors, written_sectors;
} ata_io_stats_t;

/* Successful 512-byte sectors for this device, modulo 2^32. No device I/O. */
ata_io_stats_t ata_io_stats(int index);

/* Let ata_write() change a disk (see above). Until the next ata_init(). */
void ata_allow_writes(int index);

#ifdef GEMOS_SELFTEST
/* Self-test: a slow disk. Every sector written takes this many more
 * milliseconds (busy waiting, like a disk that is slow to answer); 0 ends
 * it. */
void ata_set_selftest_delay(uint32_t ms_per_sector);
#endif

#endif
