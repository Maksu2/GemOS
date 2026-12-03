#ifndef UHCI_H
#define UHCI_H

#include <stdint.h>

int uhci_init(void);
int uhci_ports(void);
int uhci_port_connected(int port);
int uhci_port_reset(int port, int *low_speed);
void uhci_port_disable(int port);

int uhci_control(uint8_t address, uint8_t max_packet, const uint8_t *setup,
                 void *data, uint32_t length, uint32_t *done, uint32_t timeout_ms);
void uhci_bulk_open(uint8_t address, uint8_t in_endpoint, uint16_t in_packet,
                    uint8_t out_endpoint, uint16_t out_packet);
void uhci_bulk_reset_toggle(int in);
int uhci_bulk(int in, void *data, uint32_t length, uint32_t *done,
              uint32_t timeout_ms);

#endif
