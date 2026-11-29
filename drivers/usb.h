#ifndef USB_H
#define USB_H

#include <stdint.h>

/*
 * USB sticks (mass storage, Bulk-Only Transport with SCSI commands), read
 * only, on the OHCI controller of the machine (drivers/ohci.c; the
 * Toshiba Satellite 2060CDS has an NEC one, QEMU: -device pci-ohci). USB
 * 1.1 full speed, 12 Mbit/s: a stick of today answers at that speed too.
 *
 * usb_init() at boot finds the controller and powers its ports. A stick is
 * looked for only when someone wants to read one:
 *
 *   usb_disk_begin()  reset the ports, find a stick on one, set it up and
 *                     wait until it is ready
 *   usb_disk_read()   any 512-byte sectors, as often as needed
 *   usb_disk_end()    for the next caller
 *
 * Only process context (a syscall) may use it, one caller at a time;
 * every wait has a time limit and gives the CPU to other tasks. A stick
 * plugged in or out is noticed at the next usb_disk_begin(). Hubs and
 * low-speed devices (keyboards, mice) are left alone.
 */

#define USB_SECTOR_SIZE 512U

enum {
  USB_OK = 0,
  USB_ERR_NO_CONTROLLER = -60, /* no OHCI controller */
  USB_ERR_NO_DEVICE = -61,     /* no USB stick plugged in */
  USB_ERR_IO = -62,            /* the stick or the controller reported an error */
  USB_ERR_TIMEOUT = -63,       /* no answer in time */
  USB_ERR_BUSY = -64,          /* another caller is between begin and end */
  USB_ERR_RANGE = -65,         /* a sector past the end of the stick */
  USB_ERR_STOPPED = -66,       /* the calling process is being killed */
  USB_ERR_UNSUPPORTED = -67,   /* a USB device, but no stick GemOS can read */
  USB_ERR_STALL = -68,         /* an endpoint stalled (inside the driver) */
};

/* At boot, before process_init (the controller's registers are mapped
 * into the kernel's page tables). */
void usb_init(void);

int usb_disk_begin(void); /* on an error it has ended by itself */
uint32_t usb_disk_sectors(void);
int usb_disk_read(uint32_t lba, uint32_t count, void *buf);
void usb_disk_end(void);

/* Short English description of a USB_ERR_* code, for logs. */
const char *usb_error(int error);

#endif
