#ifndef GEMOS_BMP_H
#define GEMOS_BMP_H

#include "canvas.h"

/* 24-bit uncompressed Windows BMP, including top-down input. Output is
 * bottom-up with a BITMAPINFOHEADER. Free returned storage with free(). */
int32_t gemos_bmp_decode(const uint8_t *bytes, size_t length, gemos_surface_t *out);
int32_t gemos_bmp_encode(const gemos_surface_t *image, uint8_t **bytes, size_t *length);

#endif
