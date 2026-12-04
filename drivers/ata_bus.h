#ifndef ATA_BUS_H
#define ATA_BUS_H

#include "ata.h"
#include <stdint.h>

/*
 * The parts of an IDE channel that the ATA disk driver (ata.c) and the
 * ATAPI CD driver (atapi.c) share. Keep the channel exclusively owned
 * across a command and any error recovery, including cooperative waits.
 */
void ata_bus_lock(const ata_device_t *dev);
void ata_bus_unlock(const ata_device_t *dev);

uint8_t ata_alt_status(const ata_device_t *dev);

/* 400 ns for the drive to put its status on the bus after a select */
void ata_delay_400ns(const ata_device_t *dev);

/* ATA_OK when BSY is clear, ATA_ERR_DEVICE when it cleared with ERR or DF,
 * ATA_ERR_TIMEOUT / ATA_ERR_NO_DEVICE otherwise. */
int ata_wait_not_busy(const ata_device_t *dev, uint32_t timeout_ms);

/* Software reset of the channel (both drives on it), after a command that
 * timed out. */
void ata_reset_channel(const ata_device_t *dev);

/* The model string from words 27-46 of IDENTIFY (PACKET) DEVICE data. */
void ata_copy_model(ata_device_t *dev, const uint16_t *identify);

/* ata_init found the ATAPI signature at this position: atapi.c asks the
 * drive what it is and keeps it if it is a CD-ROM. */
void atapi_probe(const ata_device_t *position, const char *name);

#endif
