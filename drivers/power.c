/*
 * Power off (see power.h)
 */

#include "power.h"
#include "acpi.h"
#include "pic.h"
#include "pit.h"
#include "serial.h"
#include <io.h>
#include <string.h>

/* Stage 2 no longer uses its 32 KiB disk read buffer once in the kernel. */
#define APM_BUFFER 0x20000U
extern const uint8_t apm_thunk_start[], apm_thunk_end[];

/* Time for the machine to act on the write; the PIT stopwatch also runs
 * with interrupts off */
#define POWER_WAIT_MS 200

static void power_wait(void) {
  pit_stopwatch_t watch;

  pit_stopwatch_start(&watch);
  while (pit_stopwatch_ms(&watch) < POWER_WAIT_MS) {
  }
}

void power_off(void) {
  serial_print("[POWER] Powering off\n");
  serial_drain();
  __asm__ volatile("cli");

  if (acpi_enter_s5()) {
    power_wait();
  }

  serial_print("[POWER] Trying BIOS APM\n");
  serial_drain();
  void *scratch = (void *)APM_BUFFER;
  memcpy(scratch, apm_thunk_start, (size_t)(apm_thunk_end - apm_thunk_start));
  /* The firmware runs on the real-mode IVT. The PIC is still programmed
   * with kernel vectors, so mask every IRQ before handing it control. */
  outb(PIC1_DATA, 0xff);
  outb(PIC2_DATA, 0xff);
  outb(0x70, 0x8d);
  int apm_detected = ((int (*)(void))scratch)();
  outb(0x70, 0x0d);
  serial_print(apm_detected ? "[POWER] APM returned without powering off\n"
                            : "[POWER] No BIOS APM interface\n");
  serial_print("[POWER] Still running: firmware did not power off, halted\n");
  serial_drain();
  for (;;) {
    __asm__ volatile("hlt");
  }
}

/* Restart through the keyboard controller's reset line; if that does
 * nothing, a triple fault (an empty IDT and an interrupt) resets the CPU. */
void power_restart(void) {
  static const struct {
    uint16_t limit;
    uint32_t base;
  } __attribute__((packed)) no_idt = {0, 0};

  serial_print("[POWER] Restarting\n");
  serial_drain();
  __asm__ volatile("cli");
  for (int i = 0; i < 100000 && (inb(0x64) & 0x02U) != 0U; ++i) {
  }
  outb(0x64, 0xFE);
  power_wait();
  __asm__ volatile("lidt %0; int3" : : "m"(no_idt));
  for (;;) {
    __asm__ volatile("hlt");
  }
}
