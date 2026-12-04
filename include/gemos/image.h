#ifndef GEMOS_IMAGE_H
#define GEMOS_IMAGE_H

#include "canvas.h"

/* The image owns its pixel buffer. Release it with free(). Alpha is
 * composited on white. PNG/JPEG shrink by powers of two up to eight to
 * meet the specified maximum dimensions. */
int32_t gemos_png_decode(const uint8_t *bytes, size_t length, uint32_t max_width,
                         uint32_t max_height, gemos_surface_t *out);
int32_t gemos_jpeg_decode(const uint8_t *bytes, size_t length, uint32_t max_width,
                          uint32_t max_height, gemos_surface_t *out);
int32_t gemos_png_encode(const gemos_surface_t *image, uint8_t **bytes, size_t *length);
int32_t gemos_image_open(const char *path, uint32_t max_width, uint32_t max_height,
                          gemos_surface_t *out);
int gemos_image_suffix(const char *path, const char *extension);

#endif
