/*
 * ATAPI CD drives (drivers/atapi.h): SCSI packets over the IDE task file,
 * PIO, polled (IRQ 14/15 stay masked at the PIC).
 *
 * A packet command: select the drive, write the byte count limit for one
 * data block into LBA_MID/LBA_HI, PACKET (0xA0), wait for DRQ, write the
 * 12 command bytes as 6 words. Then, until the drive clears BSY without
 * DRQ: each DRQ block holds as many bytes as LBA_MID/LBA_HI say. ERR at the
 * end means CHECK CONDITION: REQUEST SENSE says why (no disc, the disc is
 * still spinning up, the disc was changed, a read error).
 */

#include "atapi.h"

#include "../include/io.h"
#include "../kernel/scheduler.h"
#include "ata_bus.h"
#include "pit.h"
#include "serial.h"
#include <stddef.h>
#include <string.h>

#define REG_DATA 0
#define REG_FEATURES 1
#define REG_BYTES_LO 4 /* LBA_MID: byte count of a data block */
#define REG_BYTES_HI 5 /* LBA_HI */
#define REG_DRIVE 6
#define REG_STATUS 7
#define REG_COMMAND 7

#define SR_ERR 0x01
#define SR_DRQ 0x08
#define SR_DF 0x20
#define SR_BSY 0x80

#define CMD_PACKET 0xA0
#define CMD_IDENTIFY_PACKET 0xA1

#define SCSI_TEST_UNIT_READY 0x00
#define SCSI_REQUEST_SENSE 0x03
#define SCSI_START_STOP_UNIT 0x1B
#define SCSI_PREVENT_ALLOW 0x1E
#define SCSI_READ_CAPACITY 0x25
#define SCSI_READ_10 0x28

#define SENSE_NOT_READY 0x02
#define SENSE_UNIT_ATTENTION 0x06
#define ASC_NO_MEDIUM 0x3A

#define DEVICE_TYPE_CDROM 0x05

#define PROBE_TIMEOUT_MS 5000U
/* A drive may keep BSY while it spins a disc up, or while the tray moves */
#define COMMAND_TIMEOUT_MS 30000U
/* How long atapi_begin waits for a disc that is spinning up */
#define READY_TIMEOUT_MS 20000U
#define READY_POLL_MS 100U
#define READ_CHUNK 16U /* sectors per READ(10): 32 KB */
#define READ_RETRIES 3
#define BLOCK_LIMIT 0xF800U /* byte count limit per DRQ block, even */

#define CHECK_CONDITION 1 /* packet() only: the drive set ERR */

typedef struct {
  ata_device_t dev;
  const char *position;
  int packet_words; /* 6 (12-byte packets) or 8 (16-byte) */
} drive_t;

typedef struct {
  uint8_t key;
  uint8_t asc;
} sense_t;

static drive_t drives[ATAPI_MAX_DRIVES];
static int drive_count;
static int busy;
static drive_t *current;
static uint32_t disc_sectors; /* from READ CAPACITY; 0 = not known */

/* -- the task file ----------------------------------------------------------- */

static void select_drive(const drive_t *d) {
  outb(d->dev.io_base + REG_DRIVE, (uint8_t)(0xA0 | (d->dev.slave << 4)));
  ata_delay_400ns(&d->dev);
}

/* BSY and DRQ clear: the drive takes a new command. */
static int wait_idle(const drive_t *d, uint32_t timeout_ms) {
  pit_stopwatch_t watch;

  pit_stopwatch_start(&watch);
  do {
    uint8_t status = ata_alt_status(&d->dev);

    if (status == 0xFF) {
      return ATAPI_ERR_NO_DRIVE;
    }
    if ((status & (SR_BSY | SR_DRQ)) == 0) {
      return ATAPI_OK;
    }
    scheduler_preempt_point();
  } while (pit_stopwatch_ms(&watch) < timeout_ms);
  return ATAPI_ERR_TIMEOUT;
}

/* BSY clear; *status is the status register then. */
static int wait_ready(const drive_t *d, uint32_t timeout_ms, uint8_t *status) {
  pit_stopwatch_t watch;

  pit_stopwatch_start(&watch);
  do {
    *status = ata_alt_status(&d->dev);
    if (*status == 0xFF) {
      return ATAPI_ERR_NO_DRIVE;
    }
    if ((*status & SR_BSY) == 0) {
      return ATAPI_OK;
    }
    scheduler_preempt_point();
  } while (pit_stopwatch_ms(&watch) < timeout_ms);
  return ATAPI_ERR_TIMEOUT;
}

/* One packet command; data from the drive goes to buf (length bytes at
 * most, the rest is read and dropped). ATAPI_OK, CHECK_CONDITION or an
 * error; *moved is how many bytes the drive sent. */
static int packet(const drive_t *d, const uint8_t *command, uint8_t *buf,
                  uint32_t length, uint32_t *moved) {
  const ata_device_t *dev = &d->dev;
  uint32_t limit = length < BLOCK_LIMIT ? length : BLOCK_LIMIT;
  uint8_t status;
  int result;

  *moved = 0;
  select_drive(d);
  result = wait_idle(d, COMMAND_TIMEOUT_MS);
  if (result != ATAPI_OK) {
    goto failed;
  }
  outb(dev->io_base + REG_FEATURES, 0); /* PIO, no DMA */
  outb(dev->io_base + REG_BYTES_LO, (uint8_t)limit);
  outb(dev->io_base + REG_BYTES_HI, (uint8_t)(limit >> 8));
  outb(dev->io_base + REG_COMMAND, CMD_PACKET);
  ata_delay_400ns(dev);

  /* the drive asks for the command bytes with DRQ */
  result = wait_ready(d, PROBE_TIMEOUT_MS, &status);
  if (result != ATAPI_OK) {
    goto failed;
  }
  if (status & (SR_ERR | SR_DF)) {
    return CHECK_CONDITION;
  }
  if ((status & SR_DRQ) == 0) {
    result = ATAPI_ERR_IO;
    goto failed;
  }
  for (int i = 0; i < d->packet_words; ++i) {
    uint16_t word = i < 6 ? (uint16_t)(command[i * 2] |
                                       (command[i * 2 + 1] << 8))
                          : 0;
    outw(dev->io_base + REG_DATA, word);
  }

  for (;;) {
    uint32_t bytes;

    ata_delay_400ns(dev);
    result = wait_ready(d, COMMAND_TIMEOUT_MS, &status);
    if (result != ATAPI_OK) {
      goto failed;
    }
    status = inb(dev->io_base + REG_STATUS); /* also ends the interrupt */
    if (status & (SR_ERR | SR_DF)) {
      return CHECK_CONDITION;
    }
    if ((status & SR_DRQ) == 0) {
      return ATAPI_OK; /* the command is done */
    }
    bytes = inb(dev->io_base + REG_BYTES_LO) |
            ((uint32_t)inb(dev->io_base + REG_BYTES_HI) << 8);
    if (bytes == 0 || *moved > length + BLOCK_LIMIT) {
      result = ATAPI_ERR_IO; /* a drive that makes no sense */
      goto failed;
    }
    for (uint32_t i = 0; i < bytes; i += 2) {
      uint16_t word = inw(dev->io_base + REG_DATA);

      if (*moved < length) {
        buf[(*moved)++] = (uint8_t)word;
      } else {
        ++*moved;
      }
      if (i + 1 < bytes) {
        if (*moved < length) {
          buf[(*moved)++] = (uint8_t)(word >> 8);
        } else {
          ++*moved;
        }
      }
    }
  }

failed:
  if (result == ATAPI_ERR_TIMEOUT || result == ATAPI_ERR_IO) {
    ata_reset_channel(dev); /* it may still hold data for us */
  }
  return result;
}

static int request_sense(const drive_t *d, sense_t *sense) {
  uint8_t command[12] = {SCSI_REQUEST_SENSE, 0, 0, 0, 18};
  uint8_t data[18];
  uint32_t moved;
  int result;

  memset(data, 0, sizeof(data));
  result = packet(d, command, data, sizeof(data), &moved);
  sense->key = (uint8_t)(data[2] & 0x0F);
  sense->asc = data[12];
  return result == ATAPI_OK && moved >= 14 ? ATAPI_OK : ATAPI_ERR_IO;
}

/* A packet command with the reason when it fails: CHECK_CONDITION with
 * *sense filled in (key 0xFF when even REQUEST SENSE failed). */
static int run(const drive_t *d, const uint8_t *command, void *buf,
               uint32_t length, uint32_t *moved, sense_t *sense) {
  ata_bus_lock(&d->dev);
  int result = packet(d, command, (uint8_t *)buf, length, moved);

  if (result == CHECK_CONDITION && request_sense(d, sense) != ATAPI_OK) {
    sense->key = 0xFF;
    sense->asc = 0;
  }
  ata_bus_unlock(&d->dev);
  return result;
}

static int pause_ms(uint32_t ms) {
  pit_stopwatch_t watch;

  pit_stopwatch_start(&watch);
  do {
    scheduler_preempt_point();
    if (scheduler_kill_pending()) {
      return ATAPI_ERR_STOPPED;
    }
  } while (pit_stopwatch_ms(&watch) < ms);
  return ATAPI_OK;
}

/* -- finding the drives ------------------------------------------------------ */

void atapi_probe(const ata_device_t *position, const char *name) {
  drive_t *d;
  uint16_t identify[256];
  uint8_t status;
  int type;

  if (drive_count >= ATAPI_MAX_DRIVES) {
    return;
  }
  d = &drives[drive_count];
  d->dev = *position;
  d->position = name;
  select_drive(d);
  outb(d->dev.io_base + REG_COMMAND, CMD_IDENTIFY_PACKET);
  ata_delay_400ns(&d->dev);
  if (wait_ready(d, PROBE_TIMEOUT_MS, &status) != ATAPI_OK ||
      (status & (SR_ERR | SR_DF)) || (status & SR_DRQ) == 0) {
    return;
  }
  for (int i = 0; i < 256; ++i) {
    identify[i] = inw(d->dev.io_base + REG_DATA);
  }
  /* word 0: bits 15-14 = 10b for ATAPI, 12-8 the device type, 1-0 the
   * packet size (00b 12 bytes, 01b 16 bytes) */
  type = (identify[0] >> 8) & 0x1F;
  ata_copy_model(&d->dev, identify);
  serial_print("[ATAPI] ");
  serial_print(name);
  serial_print(": ");
  serial_print(d->dev.model);
  if ((identify[0] >> 14) != 2 || type != DEVICE_TYPE_CDROM) {
    serial_print(", not a CD drive\n");
    return;
  }
  d->packet_words = (identify[0] & 3) == 1 ? 8 : 6;
  d->dev.present = 1;
  d->dev.sectors = 0;
  ++drive_count;
  serial_print(", CD drive\n");
}

int atapi_drive_count(void) { return drive_count; }

const char *atapi_model(int drive) {
  return drive >= 0 && drive < drive_count ? drives[drive].dev.model : "";
}

const char *atapi_position(int drive) {
  return drive >= 0 && drive < drive_count ? drives[drive].position : "";
}

/* -- using a drive ----------------------------------------------------------- */

static int read_capacity(const drive_t *d, uint32_t *sectors) {
  uint8_t command[12] = {SCSI_READ_CAPACITY};
  uint8_t data[8];
  uint32_t moved;
  sense_t sense;
  uint32_t last;
  uint32_t block;

  if (run(d, command, data, sizeof(data), &moved, &sense) != ATAPI_OK ||
      moved < sizeof(data)) {
    return ATAPI_ERR_IO;
  }
  last = ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
         ((uint32_t)data[2] << 8) | data[3];
  block = ((uint32_t)data[4] << 24) | ((uint32_t)data[5] << 16) |
          ((uint32_t)data[6] << 8) | data[7];
  if (block != ATAPI_SECTOR_SIZE) {
    return ATAPI_ERR_IO; /* not a data CD */
  }
  *sectors = last + 1U;
  return ATAPI_OK;
}

/* TEST UNIT READY until the disc is ready: a disc just put in spins up
 * for a few seconds (NOT READY), and the first command after a change
 * reports UNIT ATTENTION once. */
static int wait_for_disc(const drive_t *d) {
  uint8_t command[12] = {SCSI_TEST_UNIT_READY};
  pit_stopwatch_t watch;
  uint32_t moved;
  sense_t sense;

  pit_stopwatch_start(&watch);
  for (;;) {
    int result = run(d, command, NULL, 0, &moved, &sense);

    if (result == ATAPI_OK) {
      return ATAPI_OK;
    }
    if (result != CHECK_CONDITION) {
      return result;
    }
    if (sense.key == SENSE_NOT_READY && sense.asc == ASC_NO_MEDIUM) {
      return ATAPI_ERR_NO_DISC;
    }
    if (sense.key != SENSE_NOT_READY && sense.key != SENSE_UNIT_ATTENTION) {
      return ATAPI_ERR_IO;
    }
    if (pit_stopwatch_ms(&watch) >= READY_TIMEOUT_MS) {
      return ATAPI_ERR_TIMEOUT;
    }
    result = pause_ms(sense.key == SENSE_UNIT_ATTENTION ? 1U : READY_POLL_MS);
    if (result != ATAPI_OK) {
      return result;
    }
  }
}

int atapi_begin(int drive) {
  int result;

  if (drive < 0 || drive >= drive_count) {
    return ATAPI_ERR_NO_DRIVE;
  }
  if (busy) {
    return ATAPI_ERR_BUSY;
  }
  busy = 1;
  current = &drives[drive];
  disc_sectors = 0;
  result = wait_for_disc(current);
  if (result == ATAPI_OK && read_capacity(current, &disc_sectors) != ATAPI_OK) {
    disc_sectors = 0; /* reads past the end will fail on their own */
  }
  if (result != ATAPI_OK) {
    atapi_end();
  }
  return result;
}

void atapi_end(void) {
  current = NULL;
  busy = 0;
}

int atapi_read(uint32_t lba, uint32_t count, void *buf) {
  uint8_t *out = (uint8_t *)buf;

  if (current == NULL) {
    return ATAPI_ERR_NO_DRIVE;
  }
  if (disc_sectors != 0U &&
      (lba >= disc_sectors || count > disc_sectors - lba)) {
    return ATAPI_ERR_RANGE;
  }
  while (count > 0U) {
    uint32_t n = count < READ_CHUNK ? count : READ_CHUNK;
    uint8_t command[12] = {SCSI_READ_10,          0,
                           (uint8_t)(lba >> 24),  (uint8_t)(lba >> 16),
                           (uint8_t)(lba >> 8),   (uint8_t)lba,
                           0,                     (uint8_t)(n >> 8),
                           (uint8_t)n};
    int result = ATAPI_ERR_IO;

    for (int attempt = 0; attempt < READ_RETRIES; ++attempt) {
      uint32_t moved;
      sense_t sense;

      result = run(current, command, out, n * ATAPI_SECTOR_SIZE, &moved,
                   &sense);
      if (result == ATAPI_OK && moved == n * ATAPI_SECTOR_SIZE) {
        break;
      }
      if (result == CHECK_CONDITION && sense.key == SENSE_UNIT_ATTENTION) {
        return ATAPI_ERR_CHANGED;
      }
      if (result == CHECK_CONDITION && sense.key == SENSE_NOT_READY &&
          sense.asc == ASC_NO_MEDIUM) {
        return ATAPI_ERR_NO_DISC;
      }
      if (result == ATAPI_ERR_NO_DRIVE) {
        return result;
      }
      result = ATAPI_ERR_IO;
    }
    if (result != ATAPI_OK) {
      serial_print("[ATAPI] Read failed at sector ");
      serial_print_dec(lba);
      serial_print("\n");
      return result;
    }
    out += n * ATAPI_SECTOR_SIZE;
    lba += n;
    count -= n;
    result = pause_ms(0);
    if (result != ATAPI_OK) {
      return result;
    }
  }
  return ATAPI_OK;
}

int atapi_eject(int drive) {
  uint8_t allow[12] = {SCSI_PREVENT_ALLOW};
  uint8_t eject[12] = {SCSI_START_STOP_UNIT, 0, 0, 0, 0x02}; /* LoEj, stop */
  uint32_t moved;
  sense_t sense;
  int result;

  if (drive < 0 || drive >= drive_count) {
    return ATAPI_ERR_NO_DRIVE;
  }
  if (busy) {
    return ATAPI_ERR_BUSY;
  }
  busy = 1;
  (void)run(&drives[drive], allow, NULL, 0, &moved, &sense);
  result = run(&drives[drive], eject, NULL, 0, &moved, &sense);
  if (result == CHECK_CONDITION) {
    /* once more: the first command after a change reports it */
    result = run(&drives[drive], eject, NULL, 0, &moved, &sense);
  }
  busy = 0;
  return result == ATAPI_OK ? ATAPI_OK
         : result == CHECK_CONDITION ? ATAPI_ERR_IO
                                     : result;
}

const char *atapi_error(int error) {
  switch (error) {
  case ATAPI_OK: return "no error";
  case ATAPI_ERR_NO_DRIVE: return "no CD drive";
  case ATAPI_ERR_NO_DISC: return "no CD in the drive";
  case ATAPI_ERR_IO: return "the CD could not be read";
  case ATAPI_ERR_TIMEOUT: return "the CD drive did not answer in time";
  case ATAPI_ERR_BUSY: return "the CD drive is busy";
  case ATAPI_ERR_RANGE: return "a sector past the end of the CD";
  case ATAPI_ERR_STOPPED: return "the process was killed";
  case ATAPI_ERR_CHANGED: return "the CD was changed";
  default: return "unknown CD error";
  }
}
