#ifndef GEMOS_USB_FILES_ABI_H
#define GEMOS_USB_FILES_ABI_H

#include "fs_abi.h"

/* SYS_usb_directory (ref, first, page, opened_directory).
 * A zero ref opens the current stick's root. A nonzero entry opens a
 * child directory. The returned page uses generation as a media token
 * and inode as an entry token relative to opened_directory.
 *
 * SYS_usb_copy (ref, destination) stages a file or directory tree on
 * GemFS. The destination must not exist. USB is always read-only.
 */
typedef struct {
  uint32_t media;
  uint32_t directory;
  uint32_t entry;
} gemos_usb_ref_t;

#endif
