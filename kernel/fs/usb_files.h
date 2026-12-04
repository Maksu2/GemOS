#ifndef GEMOS_USB_FILES_H
#define GEMOS_USB_FILES_H

#include <gemos/usb_files_abi.h>

int usb_files_directory(const gemos_usb_ref_t *ref, uint32_t first,
                        gemos_directory_page_t *page, uint32_t *directory,
                        gemos_directory_info_t *details);
int usb_files_copy(const gemos_usb_ref_t *ref, const char *target);

#endif
