#ifndef TEXTCON_H
#define TEXTCON_H

/*
 * Text console on the framebuffer, for a machine without a serial cable:
 * what the kernel logs (serial_putc) is also drawn on the screen with the
 * VGA BIOS 8x16 font (stage 2 passes its address) while GemOS starts,
 * until the desktop takes over (textcon_stop). A line that starts with
 * "[PANIC]" brings it back on a red screen, so a crash on a real machine
 * shows its reason and registers. No heap, no FPU, no locks: it also runs
 * in exception handlers.
 */

void textcon_init(void);
void textcon_stop(void);
void textcon_putc(char c);

#endif
