/*
 * OHCI host controller (drivers/ohci.h), after the OpenHCI 1.0a
 * specification. The controller reads its work from memory: endpoint
 * descriptors (ED) on a control list and a bulk list, each with a queue of
 * transfer descriptors (TD) from HeadP up to TailP, which always points to
 * an empty TD. Giving it work: fill that empty TD and the ones after it,
 * add a new empty one, move TailP to it, set ControlListFilled or
 * BulkListFilled. The controller retires each TD with a condition code
 * and moves HeadP on; an error halts the ED (bit 0 of HeadP).
 *
 * The kernel's RAM is mapped 1:1, so the addresses of these structures and
 * of the buffers are the physical ones the controller uses.
 */

#include "ohci.h"

#include "../kernel/memory/paging.h"
#include "../kernel/scheduler.h"
#include "pci.h"
#include "pit.h"
#include "serial.h"
#include <stddef.h>
#include <string.h>

/* registers */
#define REG_REVISION 0x00
#define REG_CONTROL 0x04
#define REG_COMMAND_STATUS 0x08
#define REG_INTERRUPT_STATUS 0x0C
#define REG_INTERRUPT_DISABLE 0x14
#define REG_HCCA 0x18
#define REG_CONTROL_HEAD 0x20
#define REG_CONTROL_CURRENT 0x24
#define REG_BULK_HEAD 0x28
#define REG_BULK_CURRENT 0x2C
#define REG_FM_INTERVAL 0x34
#define REG_PERIODIC_START 0x40
#define REG_LS_THRESHOLD 0x44
#define REG_RH_DESCRIPTOR_A 0x48
#define REG_RH_STATUS 0x50
#define REG_RH_PORT 0x54 /* + 4 per port */

#define CONTROL_CBSR_4_1 0x03U
#define CONTROL_CLE 0x10U
#define CONTROL_BLE 0x20U
#define CONTROL_HCFS 0xC0U
#define CONTROL_OPERATIONAL 0x80U
#define CONTROL_RESUME 0x40U
#define CONTROL_IR 0x100U /* the BIOS (SMM) owns the controller */

#define COMMAND_HCR 0x01U
#define COMMAND_CLF 0x02U
#define COMMAND_BLF 0x04U
#define COMMAND_OCR 0x08U

#define STATUS_WDH 0x02U
#define STATUS_SF 0x04U

#define RH_A_PORTS 0xFFU
#define RH_A_NPS 0x200U /* no power switching: always powered */
#define RH_STATUS_LPSC 0x10000U

#define PORT_CCS 0x01U
#define PORT_PES 0x02U
#define PORT_PRS 0x10U
#define PORT_PPS 0x100U
#define PORT_LSDA 0x200U
#define PORT_CHANGES 0x1F0000U
#define PORT_PRSC 0x100000U

/* ED info */
#define ED_SPEED_LOW 0x2000U
#define ED_SKIP 0x4000U
#define ED_HALTED 0x1U
#define ED_CARRY 0x2U

/* TD info */
#define TD_ROUNDING 0x40000U
#define TD_SETUP 0x00000U
#define TD_OUT 0x80000U
#define TD_IN 0x100000U
#define TD_NO_INTERRUPT 0xE00000U
#define TD_DATA0 0x2000000U
#define TD_DATA1 0x3000000U
#define TD_TOGGLE_FROM_ED 0x0U
#define TD_CC_SHIFT 28
#define TD_NOT_ACCESSED 0xF0000000U

#define CC_NO_ERROR 0
#define CC_STALL 4
#define CC_NOT_RESPONDING 5
#define CC_DATA_UNDERRUN 9

#define TDS_PER_PIPE 8
#define TD_BYTES 4096U /* one TD crosses one page at most */
#define PORTS_MAX 15

typedef struct {
  uint32_t info;
  uint32_t tail;
  uint32_t head;
  uint32_t next;
} ed_t;

typedef struct {
  uint32_t info;
  uint32_t buffer; /* current buffer pointer; 0 when all moved */
  uint32_t next;
  uint32_t end;    /* last byte */
} td_t;

typedef struct {
  volatile ed_t *ed;
  volatile td_t *tds;
  int empty; /* the TD TailP points to */
  uint32_t filled; /* COMMAND_CLF or COMMAND_BLF */
} pipe_t;

typedef struct {
  uint32_t info;
  void *buffer;
  uint32_t length;
} piece_t;

static volatile uint32_t *regs;
static uint8_t hcca[256] __attribute__((aligned(256)));
static ed_t eds[3] __attribute__((aligned(16)));
static td_t tds[3][TDS_PER_PIPE] __attribute__((aligned(16)));
static uint8_t setup_packet[8] __attribute__((aligned(16)));
static pipe_t pipes[3]; /* control, bulk in, bulk out */
static int port_count;
static int booting;

enum { PIPE_CONTROL = 0, PIPE_IN = 1, PIPE_OUT = 2 };

static uint32_t reg_read(uint32_t reg) { return regs[reg / 4U]; }

static void reg_write(uint32_t reg, uint32_t value) { regs[reg / 4U] = value; }

static uint32_t address_of(volatile const void *p) {
  return (uint32_t)(uintptr_t)p;
}

int ohci_sleep(uint32_t ms) {
  pit_stopwatch_t watch;

  pit_stopwatch_start(&watch);
  do {
    if (!booting) {
      scheduler_preempt_point();
      if (scheduler_kill_pending()) {
        return USB_ERR_STOPPED;
      }
    }
  } while (pit_stopwatch_ms(&watch) < ms);
  return USB_OK;
}

/* until (register & mask) == want, or the time is up */
static int wait_for(uint32_t reg, uint32_t mask, uint32_t want,
                    uint32_t timeout_ms) {
  pit_stopwatch_t watch;

  pit_stopwatch_start(&watch);
  while ((reg_read(reg) & mask) != want) {
    if (pit_stopwatch_ms(&watch) >= timeout_ms) {
      return USB_ERR_TIMEOUT;
    }
  }
  return USB_OK;
}

/* the start of the next 1 ms frame */
static void wait_frame(void) {
  reg_write(REG_INTERRUPT_STATUS, STATUS_SF);
  (void)wait_for(REG_INTERRUPT_STATUS, STATUS_SF, STATUS_SF, 10);
}

static void pipe_init(int index, uint32_t filled) {
  pipe_t *pipe = &pipes[index];

  pipe->ed = &eds[index];
  pipe->tds = tds[index];
  pipe->empty = 0;
  pipe->filled = filled;
  memset((void *)pipe->tds, 0, sizeof(tds[index]));
  pipe->ed->info = ED_SKIP;
  pipe->ed->tail = address_of(&pipe->tds[0]);
  pipe->ed->head = address_of(&pipe->tds[0]);
}

/* Put the pieces on the pipe and wait until they are done. */
static int run(pipe_t *pipe, const piece_t *pieces, int count,
               uint32_t timeout_ms, uint32_t *done) {
  pit_stopwatch_t watch;
  int first = pipe->empty;
  int index = first;
  int result = USB_OK;
  uint32_t head;

  for (int i = 0; i < count; ++i) {
    volatile td_t *td = &pipe->tds[index];
    int next = (index + 1) % TDS_PER_PIPE;

    td->info = pieces[i].info | TD_NO_INTERRUPT | TD_NOT_ACCESSED;
    td->buffer = pieces[i].length ? address_of(pieces[i].buffer) : 0;
    td->end = pieces[i].length
                  ? address_of(pieces[i].buffer) + pieces[i].length - 1U
                  : 0;
    td->next = address_of(&pipe->tds[next]);
    index = next;
  }
  pipe->tds[index].info = 0;
  pipe->tds[index].buffer = 0;
  pipe->tds[index].next = 0;
  pipe->tds[index].end = 0;
  __asm__ volatile("" : : : "memory");
  pipe->ed->tail = address_of(&pipe->tds[index]);
  pipe->empty = index;
  reg_write(REG_COMMAND_STATUS, pipe->filled);

  pit_stopwatch_start(&watch);
  for (;;) {
    head = pipe->ed->head;
    if ((head & ED_HALTED) || (head & ~0xFU) == pipe->ed->tail) {
      break;
    }
    if (pit_stopwatch_ms(&watch) >= timeout_ms) {
      result = USB_ERR_TIMEOUT;
      break;
    }
    if (!booting) {
      scheduler_preempt_point();
      if (scheduler_kill_pending()) {
        result = USB_ERR_STOPPED;
        break;
      }
    }
  }
  if (result != USB_OK) {
    /* take the TDs away from the controller: skip the ED for a frame */
    pipe->ed->info |= ED_SKIP;
    wait_frame();
    wait_frame();
    head = pipe->ed->head;
  }

  *done = 0;
  for (int i = 0; i < count && result == USB_OK; ++i) {
    volatile td_t *td = &pipe->tds[(first + i) % TDS_PER_PIPE];
    uint32_t cc = td->info >> TD_CC_SHIFT;

    if (cc >= 0xEU) {
      break; /* not reached: an earlier TD stopped the queue */
    }
    if (cc == CC_STALL) {
      result = USB_ERR_STALL;
    } else if (cc != CC_NO_ERROR && cc != CC_DATA_UNDERRUN) {
      result = cc == CC_NOT_RESPONDING ? USB_ERR_TIMEOUT : USB_ERR_IO;
    }
    if (pipe == &pipes[PIPE_CONTROL] && i == 0) {
      continue; /* the setup packet is not data */
    }
    *done += td->buffer == 0U
                 ? pieces[i].length
                 : td->buffer - address_of(pieces[i].buffer);
    if (result == USB_OK && td->buffer != 0U) {
      break; /* a short packet ends the transfer */
    }
  }
  if ((head & ED_HALTED) || result != USB_OK ||
      (head & ~0xFU) != pipe->ed->tail) {
    /* drop what is left; the toggle carry stays */
    pipe->ed->head = pipe->ed->tail | (head & ED_CARRY);
    pipe->ed->info &= ~ED_SKIP;
  }
  reg_write(REG_INTERRUPT_STATUS, STATUS_WDH);
  return result;
}

int ohci_control(uint8_t address, uint8_t max_packet, const uint8_t *setup,
                 void *data, uint32_t length, uint32_t *done, uint32_t timeout_ms) {
  pipe_t *pipe = &pipes[PIPE_CONTROL];
  piece_t pieces[3];
  int in = (setup[0] & 0x80U) != 0U;
  int count = 0;
  uint32_t moved;
  int result;

  if (regs == NULL) {
    return USB_ERR_NO_CONTROLLER;
  }
  if (length > TD_BYTES) {
    return USB_ERR_IO;
  }
  memcpy(setup_packet, setup, 8);
  pipe->ed->info = address | (max_packet ? (uint32_t)max_packet : 8U) << 16;
  pieces[count++] = (piece_t){TD_SETUP | TD_DATA0, setup_packet, 8};
  if (length > 0U) {
    pieces[count++] =
        (piece_t){(in ? TD_IN : TD_OUT) | TD_DATA1 | TD_ROUNDING, data, length};
  }
  pieces[count++] =
      (piece_t){(in && length > 0U ? TD_OUT : TD_IN) | TD_DATA1, NULL, 0};
  result = run(pipe, pieces, count, timeout_ms, &moved);
  if (done != NULL) {
    *done = moved;
  }
  return result;
}

void ohci_bulk_open(uint8_t address, uint8_t in_endpoint, uint16_t in_packet,
                    uint8_t out_endpoint, uint16_t out_packet) {
  pipes[PIPE_IN].ed->info = address | ((uint32_t)(in_endpoint & 0xFU) << 7) |
                            ((uint32_t)in_packet << 16);
  pipes[PIPE_OUT].ed->info = address |
                             ((uint32_t)(out_endpoint & 0xFU) << 7) |
                             ((uint32_t)out_packet << 16);
  ohci_bulk_reset_toggle(1);
  ohci_bulk_reset_toggle(0);
}

void ohci_bulk_reset_toggle(int in) {
  pipe_t *pipe = &pipes[in ? PIPE_IN : PIPE_OUT];

  pipe->ed->head = pipe->ed->tail; /* idle: DATA0 next */
}

int ohci_bulk(int in, void *data, uint32_t length, uint32_t *done,
              uint32_t timeout_ms) {
  piece_t pieces[TDS_PER_PIPE - 1];
  uint8_t *at = (uint8_t *)data;
  int count = 0;

  if (regs == NULL) {
    return USB_ERR_NO_CONTROLLER;
  }
  while (length > 0U) {
    uint32_t part = length < TD_BYTES ? length : TD_BYTES;

    if (count == TDS_PER_PIPE - 1) {
      return USB_ERR_IO; /* more than the pipe takes at once */
    }
    pieces[count++] = (piece_t){(in ? TD_IN : TD_OUT) | TD_TOGGLE_FROM_ED |
                                    TD_ROUNDING,
                                at, part};
    at += part;
    length -= part;
  }
  if (count == 0) {
    *done = 0;
    return USB_OK;
  }
  return run(&pipes[in ? PIPE_IN : PIPE_OUT], pieces, count, timeout_ms, done);
}

/* -- ports ------------------------------------------------------------------- */

int ohci_ports(void) { return regs != NULL ? port_count : 0; }

int ohci_port_connected(int port) {
  return regs != NULL && port >= 0 && port < port_count &&
         (reg_read(REG_RH_PORT + 4U * (uint32_t)port) & PORT_CCS) != 0U;
}

void ohci_port_disable(int port) {
  if (port >= 0 && port < ohci_ports())
    reg_write(REG_RH_PORT + 4U * (uint32_t)port, PORT_CCS | PORT_CHANGES);
}

int ohci_port_reset(int port, int *low_speed) {
  uint32_t reg = REG_RH_PORT + 4U * (uint32_t)port;
  uint32_t status;
  int result;

  if (!ohci_port_connected(port)) {
    return USB_ERR_NO_DEVICE;
  }
  reg_write(reg, PORT_CHANGES); /* clear old change bits */
  reg_write(reg, PORT_PRS);
  result = wait_for(reg, PORT_PRSC, PORT_PRSC, 200);
  reg_write(reg, PORT_PRSC);
  if (result != USB_OK) {
    return result;
  }
  result = ohci_sleep(20); /* reset recovery */
  if (result != USB_OK) {
    return result;
  }
  status = reg_read(reg);
  if ((status & PORT_CCS) == 0U) {
    return USB_ERR_NO_DEVICE;
  }
  if ((status & PORT_PES) == 0U) {
    return USB_ERR_IO;
  }
  *low_speed = (status & PORT_LSDA) != 0U;
  return USB_OK;
}

/* -- start ------------------------------------------------------------------- */

static void log_hex(const char *text, uint32_t value) {
  serial_print(text);
  serial_print_hex(value);
}

/* The BIOS may drive the controller for its USB keyboard emulation: from
 * SMM (InterruptRouting set) it gives it up on OwnershipChangeRequest. */
static int take_from_bios(void) {
  uint32_t control = reg_read(REG_CONTROL);

  if (control & CONTROL_IR) {
    reg_write(REG_COMMAND_STATUS, COMMAND_OCR);
    if (wait_for(REG_CONTROL, CONTROL_IR, 0, 2000) != USB_OK) {
      serial_print("[USB] The BIOS keeps the OHCI controller\n");
      return 0;
    }
    serial_print("[USB] Took the OHCI controller from the BIOS\n");
  } else if ((control & CONTROL_HCFS) != 0U &&
             (control & CONTROL_HCFS) != CONTROL_OPERATIONAL) {
    reg_write(REG_CONTROL, (control & ~CONTROL_HCFS) | CONTROL_RESUME);
    (void)ohci_sleep(20);
  }
  return 1;
}

int ohci_init(void) {
  pci_device_t dev;
  uint32_t base;
  uint32_t interval;
  uint32_t descriptor;

  if (!pci_find_class(0x0C, 0x03, 0x10, &dev)) {
    serial_print("[USB] No OHCI controller\n");
    return 0;
  }
  base = pci_memory_bar(&dev, 0);
  regs = base != 0U ? (volatile uint32_t *)paging_map_mmio(base, 4096) : NULL;
  if (regs == NULL) {
    log_hex("[USB] OHCI controller without usable registers: BAR0 0x", base);
    serial_print("\n");
    return 0;
  }
  pci_enable_memory_and_dma(&dev);
  booting = 1;

  if (!take_from_bios()) {
    regs = NULL;
    booting = 0;
    return 0;
  }
  interval = reg_read(REG_FM_INTERVAL) & 0x3FFFU;
  if (interval == 0U) {
    interval = 0x2EDF; /* 12000 bit times, less the SOF */
  }
  reg_write(REG_INTERRUPT_DISABLE, 0xFFFFFFFFU);
  reg_write(REG_COMMAND_STATUS, COMMAND_HCR);
  if (wait_for(REG_COMMAND_STATUS, COMMAND_HCR, 0, 30) != USB_OK) {
    serial_print("[USB] The OHCI controller did not reset\n");
    regs = NULL;
    booting = 0;
    return 0;
  }

  /* now in UsbSuspend: set everything up and go operational at once */
  memset(hcca, 0, sizeof(hcca));
  pipe_init(PIPE_CONTROL, COMMAND_CLF);
  pipe_init(PIPE_IN, COMMAND_BLF);
  pipe_init(PIPE_OUT, COMMAND_BLF);
  eds[PIPE_CONTROL].info = 8U << 16; /* address 0, ready */
  eds[PIPE_IN].next = address_of(&eds[PIPE_OUT]);
  reg_write(REG_FM_INTERVAL,
            0x80000000U | ((((interval - 210U) * 6U) / 7U) << 16) | interval);
  reg_write(REG_PERIODIC_START, (interval * 9U) / 10U);
  reg_write(REG_LS_THRESHOLD, 0x628);
  reg_write(REG_HCCA, address_of(hcca));
  reg_write(REG_CONTROL_HEAD, address_of(&eds[PIPE_CONTROL]));
  reg_write(REG_CONTROL_CURRENT, 0);
  reg_write(REG_BULK_HEAD, address_of(&eds[PIPE_IN]));
  reg_write(REG_BULK_CURRENT, 0);
  reg_write(REG_INTERRUPT_STATUS, 0xFFFFFFFFU);
  reg_write(REG_CONTROL, CONTROL_CBSR_4_1 | CONTROL_CLE | CONTROL_BLE |
                             CONTROL_OPERATIONAL);

  /* the root hub: power on every port */
  descriptor = reg_read(REG_RH_DESCRIPTOR_A);
  port_count = (int)(descriptor & RH_A_PORTS);
  if (port_count > PORTS_MAX) {
    port_count = PORTS_MAX;
  }
  if ((descriptor & RH_A_NPS) == 0U) {
    reg_write(REG_RH_STATUS, RH_STATUS_LPSC);
    for (int port = 0; port < port_count; ++port) {
      reg_write(REG_RH_PORT + 4U * (uint32_t)port, PORT_PPS);
    }
  }
  /* power-on to power-good (POTPGT, 2 ms units), and 100 ms for a device
   * to come up */
  (void)ohci_sleep((descriptor >> 24) * 2U + 100U);
  booting = 0;

  serial_print("[USB] OHCI ");
  serial_print_hex(dev.vendor);
  serial_print(":");
  serial_print_hex(dev.device_id);
  serial_print(" at 0x");
  serial_print_hex(base);
  serial_print(", revision ");
  serial_print_hex(reg_read(REG_REVISION) & 0xFFU);
  serial_print(", ");
  serial_print_dec((uint32_t)port_count);
  serial_print(" port(s)\n");
  for (int port = 0; port < port_count; ++port) {
    if (ohci_port_connected(port)) {
      serial_print("[USB] Port ");
      serial_print_dec((uint32_t)port + 1U);
      serial_print(": a device is plugged in\n");
    }
  }
  return 1;
}
