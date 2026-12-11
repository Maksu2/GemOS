#ifndef GEMOS_RTL8139_H
#define GEMOS_RTL8139_H

#include <stdint.h>

#define RTL8139_FRAME_MAX 1514U

int rtl8139_open(uint8_t mac[6]);
int rtl8139_send(const void *frame, uint16_t length);
/* Returns a frame length, or zero when there is no deliverable frame. */
uint16_t rtl8139_receive(void *frame);

#endif
