#ifndef IRQ_H
#define IRQ_H

#include <stdint.h>

/*
 * Short critical sections for state shared with interrupt handlers.
 * Kernel code is never preempted (see kernel/scheduler.c), so these are
 * only needed around data that an IRQ handler also touches.
 */

/* Disable interrupts; returns the previous EFLAGS for irq_restore(). */
static inline uint32_t irq_save(void) {
  uint32_t flags;
  __asm__ volatile("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
  return flags;
}

/* Re-enable interrupts if they were enabled when irq_save() ran.
 *
 * sti lets them in only after the instruction that follows it. When that is
 * a ret or a jump, QEMU goes on without looking whether one is waiting, so a
 * loop that kept asking timer_get_ticks() for the time held up the very
 * clock it waited for (one tick in 200 got through). The nop gives a
 * waiting interrupt its moment. */
static inline void irq_restore(uint32_t flags) {
  if (flags & 0x200U) {
    __asm__ volatile("sti; nop" : : : "memory");
  }
}

/* Unconditionally, for code that knows the state: a syscall turns
 * interrupts on after the gate turned them off, and off again on its way
 * out. */
static inline void irq_enable(void) { __asm__ volatile("sti" : : : "memory"); }
static inline void irq_disable(void) { __asm__ volatile("cli" : : : "memory"); }

#endif /* IRQ_H */
