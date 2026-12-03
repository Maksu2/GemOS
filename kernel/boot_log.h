#ifndef BOOT_LOG_H
#define BOOT_LOG_H

/* RAM-only capture until the first desktop frame, then one bounded save. */
void boot_log_putc(char c);
void boot_log_finish(void);

#endif
