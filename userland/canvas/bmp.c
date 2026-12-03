#include <gemos/bmp.h>
#include "../common/malloc.h"

#define BMP_HEADER 54U

static uint32_t read_le(const uint8_t *bytes, unsigned count) {
  uint32_t value = 0;
  for (unsigned i = 0; i < count; ++i) value |= (uint32_t)bytes[i] << (8U * i);
  return value;
}

static void write_le(uint8_t *bytes, uint32_t value, unsigned count) {
  for (unsigned i = 0; i < count; ++i) bytes[i] = (uint8_t)(value >> (8U * i));
}

static uint32_t row_size(uint32_t width) { return (width * 3U + 3U) & ~3U; }

int32_t gemos_bmp_decode(const uint8_t *bytes, size_t length, gemos_surface_t *out) {
  if (!bytes || !out) return GEMOS_ERR_INVAL;
  if (length < BMP_HEADER || bytes[0] != 'B' || bytes[1] != 'M') return GEMOS_ERR_FORMAT;
  uint32_t declared = read_le(bytes + 2, 4);
  uint32_t offset = read_le(bytes + 10, 4);
  uint32_t dib = read_le(bytes + 14, 4);
  uint32_t width = read_le(bytes + 18, 4);
  int32_t signed_height = (int32_t)read_le(bytes + 22, 4);
  if (dib < 40 || offset < 14 || dib > offset - 14 || offset > length ||
      read_le(bytes + 26, 2) != 1 || read_le(bytes + 28, 2) != 24 ||
      read_le(bytes + 30, 4) != 0 || !width || !signed_height) return GEMOS_ERR_FORMAT;
  if (width > GEMOS_CANVAS_MAX_WIDTH || signed_height > (int32_t)GEMOS_CANVAS_MAX_HEIGHT ||
      signed_height < -(int32_t)GEMOS_CANVAS_MAX_HEIGHT) return GEMOS_ERR_TOO_BIG;

  uint32_t height = signed_height < 0 ? (uint32_t)-signed_height : (uint32_t)signed_height;
  uint32_t row = row_size(width);
  size_t pixel_bytes = (size_t)row * height;
  if (pixel_bytes > length - offset ||
      (declared && (declared > length || declared < offset ||
                    pixel_bytes > declared - offset))) return GEMOS_ERR_FORMAT;

  uint32_t *pixels = malloc((size_t)width * height * sizeof(*pixels));
  if (!pixels) return GEMOS_ERR_NOMEM;
  for (uint32_t y = 0; y < height; ++y) {
    uint32_t file_y = signed_height < 0 ? y : height - 1U - y;
    const uint8_t *src = bytes + offset + file_y * row;
    uint32_t *dst = pixels + y * width;
    for (uint32_t x = 0; x < width; ++x) dst[x] = read_le(src + x * 3U, 3);
  }
  *out = (gemos_surface_t){pixels, (int32_t)width, (int32_t)height, (int32_t)width};
  return GEMOS_OK;
}

int32_t gemos_bmp_encode(const gemos_surface_t *image, uint8_t **bytes, size_t *length) {
  if (!image || !image->pixels || !bytes || !length ||
      image->width <= 0 || (uint32_t)image->width > GEMOS_CANVAS_MAX_WIDTH ||
      image->height <= 0 || (uint32_t)image->height > GEMOS_CANVAS_MAX_HEIGHT ||
      image->stride < image->width || (uint32_t)image->stride > GEMOS_CANVAS_MAX_WIDTH)
    return GEMOS_ERR_INVAL;
  uint32_t row = row_size((uint32_t)image->width);
  uint32_t total = BMP_HEADER + row * (uint32_t)image->height;
  uint8_t *data = calloc(total, 1);
  if (!data) return GEMOS_ERR_NOMEM;

  data[0] = 'B';
  data[1] = 'M';
  write_le(data + 2, total, 4);
  write_le(data + 10, BMP_HEADER, 4);
  write_le(data + 14, 40, 4);
  write_le(data + 18, (uint32_t)image->width, 4);
  write_le(data + 22, (uint32_t)image->height, 4);
  write_le(data + 26, 1, 2);
  write_le(data + 28, 24, 2);
  write_le(data + 34, total - BMP_HEADER, 4);

  for (int32_t y = 0; y < image->height; ++y) {
    uint8_t *dst = data + BMP_HEADER + (image->height - 1 - y) * row;
    const uint32_t *src = image->pixels + y * image->stride;
    for (int32_t x = 0; x < image->width; ++x) write_le(dst + x * 3, src[x], 3);
  }
  *bytes = data;
  *length = total;
  return GEMOS_OK;
}
