#ifndef PACKAGE_H
#define PACKAGE_H

#include <gemos/package_abi.h>
#include <stdint.h>

/*
 * Packages (kernel/pkg/gpk.h, docs/PACKAGES.md): what is installed, what
 * is on a USB stick, a CD or the floppy in drive A, and installing from
 * there. Every call
 * returns GEMOS_OK / a count or a GEMOS_ERR_* code (syscall_abi.h).
 *
 * Installed apps live in /Apps/<name>/: their files and PACKAGE.INF, the
 * header of the package they came from. All are system files, so no
 * process can change or delete them.
 */

/* Put the installed apps into the Apps menu (once, at boot). */
void package_init(void);

/* Called from process context (syscalls), may take a while. */
int package_list_installed(gemos_package_info_t *out, uint32_t max);
/* source: GEMOS_PACKAGE_FLOPPY, _CD or _USB */
int package_list_medium(uint32_t source, gemos_package_info_t *out,
                        uint32_t max);
/* A system package was installed since the start: a restart makes sense */
int package_wants_restart(void);
int package_install(uint32_t source, const char *file);

#endif
