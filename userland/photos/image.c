#include <gemos/image.h>
#include <gemos/bmp.h>
#include <gemos/fs_abi.h>
#include "../common/malloc.h"
#include <string.h>

#define IMAGE_FILE_MAX (20U * 1024U * 1024U)

int gemos_image_suffix(const char *path, const char *extension) {
  size_t length = strlen(path), tail = strlen(extension);
  if (length < tail) return 0;
  path += length - tail;
  while (*extension) {
    unsigned c = (uint8_t)*path++;
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (c != (uint8_t)*extension++) return 0;
  }
  return 1;
}

int32_t gemos_image_open(const char *path, uint32_t max_width, uint32_t max_height,
                          gemos_surface_t *out) {
  gemos_file_info_t info;
  int32_t result = gemos_file_info(path, &info);
  if (result != GEMOS_OK) return result;
  if (info.type != GEMOS_FILE || info.size < 8) return GEMOS_ERR_FORMAT;
  if (info.size > IMAGE_FILE_MAX) return GEMOS_ERR_TOO_BIG;
  uint8_t *bytes = malloc(info.size);
  if (!bytes) return GEMOS_ERR_NOMEM;
  int32_t count = gemos_file_read_at(path, 0, bytes, info.size);
  if (count != (int32_t)info.size) {
    result = count < 0 ? count : GEMOS_ERR_IO;
  } else if (bytes[0] == 137 && bytes[1] == 'P') {
    result = gemos_png_decode(bytes, info.size, max_width, max_height, out);
  } else if (bytes[0] == 0xff && bytes[1] == 0xd8) {
    result = gemos_jpeg_decode(bytes, info.size, max_width, max_height, out);
  } else if (bytes[0] == 'B' && bytes[1] == 'M') {
    result = gemos_bmp_decode(bytes, info.size, out);
  } else {
    result = GEMOS_ERR_FORMAT;
  }
  free(bytes);
  return result;
}
