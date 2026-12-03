#ifndef OHCI_H
#define OHCI_H

#include "usb.h"
#include <stdint.h>

/*
 * The OHCI host controller (Open Host Controller Interface 1.0), polled:
 * its interrupt stays off, every transfer is put on the control or bulk
 * list and waited for with a time limit. One device at a time: the
 * control pipe and one bulk IN and one bulk OUT pipe. Called by usb.c.
 */

/* Find the controller on PCI, map its registers, take it from the BIOS,
 * reset it and power its ports (at boot). 1 when there is one. */
int ohci_init(void);
int ohci_ports(void);
int ohci_port_connected(int port);
void ohci_port_disable(int port);

/* Reset the port: the device on it answers at address 0 afterwards. */
int ohci_port_reset(int port, int *low_speed);

/* A control transfer: the 8-byte setup packet, then length bytes of data
 * in the direction bit 7 of setup[0] says; *done: bytes moved. */
int ohci_control(uint8_t address, uint8_t max_packet, const uint8_t *setup,
                 void *data, uint32_t length, uint32_t *done, uint32_t timeout_ms);

/* The bulk pipes of the device being used (data toggles start at DATA0). */
void ohci_bulk_open(uint8_t address, uint8_t in_endpoint, uint16_t in_packet,
                    uint8_t out_endpoint, uint16_t out_packet);
/* After CLEAR_FEATURE(ENDPOINT_HALT): the pipe starts at DATA0 again. */
void ohci_bulk_reset_toggle(int in);
int ohci_bulk(int in, void *data, uint32_t length, uint32_t *done,
              uint32_t timeout_ms);

/* Wait, giving the CPU to other tasks once the scheduler runs. */
int ohci_sleep(uint32_t ms);

#endif
