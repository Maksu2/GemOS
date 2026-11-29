/*
 * Floppy driver, drive A only (drivers/floppy.h).
 *
 * Commands go to the controller's FIFO byte by byte (MSR.RQM says when),
 * results come back the same way. Without the IRQ, the end of a seek is
 * found with SENSE INTERRUPT STATUS: it answers 0x80 (invalid command)
 * while no seek has ended. Reads use DMA channel 2 of the 8237: one whole
 * track (one head, 18 sectors) per command into track_buf, which is kept
 * as a cache until the next floppy_begin().
 */

#include "floppy.h"

#include "../kernel/scheduler.h"
#include "pit.h"
#include <io.h>
#include <stddef.h>
#include <string.h>

#define FDC_DOR 0x3F2  /* digital output: drive, motor, reset, DMA */
#define FDC_MSR 0x3F4  /* main status */
#define FDC_FIFO 0x3F5 /* command and result bytes */
#define FDC_DIR 0x3F7  /* read: bit 7 = disk changed (or none) */
#define FDC_CCR 0x3F7  /* write: data rate */

#define MSR_RQM 0x80 /* the FIFO is ready for a byte */
#define MSR_DIO 0x40 /* ... from the controller (result phase) */

#define DOR_NOT_RESET 0x04
#define DOR_DMA 0x08
#define DOR_MOTOR_A 0x10

#define CMD_SPECIFY 0x03
#define CMD_SENSE_DRIVE 0x04
#define CMD_RECALIBRATE 0x07
#define CMD_SENSE_INTERRUPT 0x08
#define CMD_SEEK 0x0F
#define CMD_READ_MFM 0x46 /* READ DATA, MFM, one head */

#define CYLINDERS 80U
#define HEADS 2U
#define TRACK_SECTORS 18U
#define TRACK_BYTES (TRACK_SECTORS * FLOPPY_SECTOR_SIZE)

#define BYTE_TIMEOUT_MS 500U
#define SEEK_TIMEOUT_MS 3000U
#define READ_TIMEOUT_MS 3000U
#define SPIN_UP_MS 300U
#define RETRIES 3

/* DMA reaches only the first 16 MB, and one transfer may not cross a
 * 64 KB line: 16 KB alignment keeps the 9 KB track inside one. */
static uint8_t track_buf[TRACK_BYTES] __attribute__((aligned(16384)));
static int cached_track = -1; /* cylinder * HEADS + head in track_buf */
static int busy;
static int current_cylinder = -1;

static uint8_t cmos_drive_types(void) {
  outb(0x70, 0x10); /* NMI stays enabled (bit 7 = 0) */
  return inb(0x71);
}

/* Let other tasks run while the disk turns; stop if this process dies. */
static int floppy_pause(void) {
  scheduler_preempt_point();
  return scheduler_kill_pending() ? FLOPPY_ERR_STOPPED : FLOPPY_OK;
}

static int fdc_wait(uint8_t want, uint32_t timeout_ms) {
  pit_stopwatch_t watch;

  pit_stopwatch_start(&watch);
  do {
    if ((inb(FDC_MSR) & (MSR_RQM | MSR_DIO)) == want) {
      return FLOPPY_OK;
    }
    if (floppy_pause() != FLOPPY_OK) {
      return FLOPPY_ERR_STOPPED;
    }
  } while (pit_stopwatch_ms(&watch) < timeout_ms);
  return FLOPPY_ERR_TIMEOUT;
}

static int fdc_send(uint8_t byte) {
  int result = fdc_wait(MSR_RQM, BYTE_TIMEOUT_MS);

  if (result == FLOPPY_OK) {
    outb(FDC_FIFO, byte);
  }
  return result;
}

static int fdc_receive(uint8_t *byte, uint32_t timeout_ms) {
  int result = fdc_wait(MSR_RQM | MSR_DIO, timeout_ms);

  if (result == FLOPPY_OK) {
    *byte = inb(FDC_FIFO);
  }
  return result;
}

static int fdc_command(const uint8_t *bytes, int count) {
  for (int i = 0; i < count; ++i) {
    int result = fdc_send(bytes[i]);
    if (result != FLOPPY_OK) {
      return result;
    }
  }
  return FLOPPY_OK;
}

/* Wait for the end of a seek or recalibrate: its interrupt status. */
static int fdc_wait_seek(uint8_t *cylinder) {
  pit_stopwatch_t watch;

  pit_stopwatch_start(&watch);
  do {
    uint8_t st0;
    uint8_t pcn = 0;
    int result = fdc_send(CMD_SENSE_INTERRUPT);

    if (result == FLOPPY_OK) {
      result = fdc_receive(&st0, BYTE_TIMEOUT_MS);
    }
    if (result != FLOPPY_OK) {
      return result;
    }
    if (st0 != 0x80U) { /* 0x80: nothing has ended yet */
      result = fdc_receive(&pcn, BYTE_TIMEOUT_MS);
      if (result != FLOPPY_OK) {
        return result;
      }
      if ((st0 & 0x20U) == 0U) { /* not a seek end: a reset leftover */
        continue;
      }
      *cylinder = pcn;
      return (st0 & 0xC0U) == 0U ? FLOPPY_OK : FLOPPY_ERR_IO;
    }
    if (floppy_pause() != FLOPPY_OK) {
      return FLOPPY_ERR_STOPPED;
    }
  } while (pit_stopwatch_ms(&watch) < SEEK_TIMEOUT_MS);
  return FLOPPY_ERR_TIMEOUT;
}

static int fdc_reset(void) {
  uint8_t specify[3] = {CMD_SPECIFY, 0xDF, 0x02}; /* SRT 3 ms, HUT, DMA */
  pit_stopwatch_t watch;
  int result;

  outb(FDC_DOR, 0x00);
  pit_stopwatch_start(&watch);
  while (pit_stopwatch_ms(&watch) < 1U) {
  }
  outb(FDC_DOR, DOR_NOT_RESET | DOR_DMA | DOR_MOTOR_A);
  /* after a reset the controller reports one interrupt per drive */
  for (int drive = 0; drive < 4; ++drive) {
    uint8_t st0;
    uint8_t pcn;

    result = fdc_send(CMD_SENSE_INTERRUPT);
    if (result == FLOPPY_OK) {
      result = fdc_receive(&st0, BYTE_TIMEOUT_MS);
    }
    if (result == FLOPPY_OK && st0 != 0x80U) {
      result = fdc_receive(&pcn, BYTE_TIMEOUT_MS);
    }
    if (result != FLOPPY_OK) {
      return result;
    }
  }
  outb(FDC_CCR, 0x00); /* 500 kbit/s: 1.44 MB disks */
  current_cylinder = -1;
  return fdc_command(specify, 3);
}

static int fdc_seek(uint8_t cylinder) {
  uint8_t command[3] = {CMD_SEEK, 0x00, cylinder};
  uint8_t reached = 0;
  int result;

  if (current_cylinder == (int)cylinder) {
    return FLOPPY_OK;
  }
  result = fdc_command(command, 3);
  if (result == FLOPPY_OK) {
    result = fdc_wait_seek(&reached);
  }
  if (result == FLOPPY_OK && reached != cylinder) {
    result = FLOPPY_ERR_IO;
  }
  current_cylinder = result == FLOPPY_OK ? (int)cylinder : -1;
  return result;
}

static int fdc_recalibrate(void) {
  uint8_t command[2] = {CMD_RECALIBRATE, 0x00};
  uint8_t reached = 0xFF;
  int result = fdc_command(command, 2);

  if (result == FLOPPY_OK) {
    result = fdc_wait_seek(&reached);
  }
  if (result == FLOPPY_OK && reached != 0U) {
    result = FLOPPY_ERR_IO;
  }
  current_cylinder = result == FLOPPY_OK ? 0 : -1;
  return result;
}

/* 8237 channel 2: TRACK_BYTES from the controller into track_buf */
static void dma_setup(void) {
  uint32_t address = (uint32_t)(uintptr_t)track_buf;
  uint32_t count = TRACK_BYTES - 1U;

  outb(0x0A, 0x06);                   /* mask channel 2 */
  outb(0x0C, 0xFF);                   /* reset the byte flip-flop */
  outb(0x04, address & 0xFFU);
  outb(0x04, (address >> 8) & 0xFFU);
  outb(0x81, (address >> 16) & 0xFFU); /* page */
  outb(0x0C, 0xFF);
  outb(0x05, count & 0xFFU);
  outb(0x05, (count >> 8) & 0xFFU);
  outb(0x0B, 0x46);                   /* single, increment, to memory, ch 2 */
  outb(0x0A, 0x02);                   /* unmask channel 2 */
}

static int read_track(uint32_t track) {
  uint8_t cylinder = (uint8_t)(track / HEADS);
  uint8_t head = (uint8_t)(track % HEADS);
  int result = FLOPPY_ERR_IO;

  for (int attempt = 0; attempt < RETRIES; ++attempt) {
    uint8_t command[9] = {CMD_READ_MFM,  (uint8_t)(head << 2), cylinder,
                          head,          1, 2, TRACK_SECTORS,  0x1B, 0xFF};
    uint8_t status[7];

    if (attempt > 0 &&
        (result == FLOPPY_ERR_STOPPED || fdc_recalibrate() == FLOPPY_ERR_STOPPED)) {
      return FLOPPY_ERR_STOPPED;
    }
    result = fdc_seek(cylinder);
    if (result != FLOPPY_OK) {
      continue;
    }
    dma_setup();
    result = fdc_command(command, 9);
    for (int i = 0; i < 7 && result == FLOPPY_OK; ++i) {
      result = fdc_receive(&status[i], i == 0 ? READ_TIMEOUT_MS : BYTE_TIMEOUT_MS);
    }
    if (result == FLOPPY_OK && (status[0] & 0xC0U) != 0U) {
      result = FLOPPY_ERR_IO;
    }
    if (result == FLOPPY_OK) {
      cached_track = (int)track;
      return FLOPPY_OK;
    }
  }
  cached_track = -1;
  return result;
}

int floppy_begin(void) {
  pit_stopwatch_t watch;
  int result;

  if ((cmos_drive_types() >> 4) != 4U) {
    return FLOPPY_ERR_NO_DRIVE;
  }
  if (busy) {
    return FLOPPY_ERR_BUSY;
  }
  busy = 1;
  cached_track = -1;
  result = fdc_reset();
  pit_stopwatch_start(&watch);
  while (result == FLOPPY_OK && pit_stopwatch_ms(&watch) < SPIN_UP_MS) {
    result = floppy_pause();
  }
  if (result == FLOPPY_OK) {
    result = fdc_recalibrate();
  }
  /* The disk-change line stays set until a seek finds a disk in the
   * drive: step away from cylinder 0 and back. */
  if (result == FLOPPY_OK) {
    result = fdc_seek(1);
  }
  if (result == FLOPPY_OK) {
    result = fdc_seek(0);
  }
  if (result == FLOPPY_OK && (inb(FDC_DIR) & 0x80U) != 0U) {
    result = FLOPPY_ERR_NO_DISK;
  }
  if (result != FLOPPY_OK) {
    floppy_end();
  }
  return result;
}

int floppy_read(uint32_t lba, uint32_t count, void *buf) {
  uint8_t *out = (uint8_t *)buf;

  if (!busy) {
    return FLOPPY_ERR_BUSY;
  }
  if (lba >= FLOPPY_SECTORS || count > FLOPPY_SECTORS - lba) {
    return FLOPPY_ERR_RANGE;
  }
  while (count > 0U) {
    uint32_t track = lba / TRACK_SECTORS;
    uint32_t first = lba % TRACK_SECTORS;
    uint32_t take = TRACK_SECTORS - first;

    if (take > count) {
      take = count;
    }
    if (cached_track != (int)track) {
      int result = read_track(track);
      if (result != FLOPPY_OK) {
        return result;
      }
    }
    memcpy(out, track_buf + first * FLOPPY_SECTOR_SIZE,
           take * FLOPPY_SECTOR_SIZE);
    out += take * FLOPPY_SECTOR_SIZE;
    lba += take;
    count -= take;
  }
  return FLOPPY_OK;
}

void floppy_end(void) {
  outb(FDC_DOR, DOR_NOT_RESET | DOR_DMA); /* motor off, drive A selected */
  cached_track = -1;
  busy = 0;
}

const char *floppy_error(int error) {
  switch (error) {
  case FLOPPY_OK: return "ok";
  case FLOPPY_ERR_NO_DRIVE: return "no floppy drive";
  case FLOPPY_ERR_NO_DISK: return "no disk in drive A";
  case FLOPPY_ERR_IO: return "the disk could not be read";
  case FLOPPY_ERR_TIMEOUT: return "the floppy controller did not answer";
  case FLOPPY_ERR_BUSY: return "the floppy drive is in use";
  case FLOPPY_ERR_RANGE: return "past the end of the disk";
  case FLOPPY_ERR_STOPPED: return "the process was killed";
  default: return "unknown floppy error";
  }
}
