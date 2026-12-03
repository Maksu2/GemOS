#ifndef POWER_H
#define POWER_H

/* Turn the machine off. Interrupts stay off from here on; if the machine
 * is still running after ACPI S5 and APM, it halts with a line in the log
 * (the caller has already said on the screen that it is safe to turn the
 * computer off). Never returns. */
void power_off(void) __attribute__((noreturn));

/* Restart the machine (the installer, after it has finished). */
void power_restart(void) __attribute__((noreturn));

#endif /* POWER_H */
