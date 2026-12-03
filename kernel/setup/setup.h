#ifndef SETUP_H
#define SETUP_H

#include <gemos/setup_abi.h>
#include <stdint.h>

/*
 * Setup mode and the installer (include/gemos/setup_abi.h). GemOS started
 * from a floppy (boot drive below 0x80: the install floppy, or the install
 * CD in El Torito floppy emulation) mounts no disk, opens GemOS Setup and
 * lets it make an ATA disk a system disk.
 */

int setup_mode(void);

/* At boot, after the apps: in setup mode, register GemOS Setup, put it in
 * the GemOS menu and open it. */
void setup_init(void);

/* Process context (syscalls); GEMOS_OK / a count or a GEMOS_ERR_* code. */
int setup_list_disks(gemos_disk_info_t *out, uint32_t max);
int setup_install(uint32_t index);
int setup_restart(void);

#endif
