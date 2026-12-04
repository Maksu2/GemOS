#ifndef GEMOS_CODEC_PRIVATE_H
#define GEMOS_CODEC_PRIVATE_H

#include <gemos/image.h>
#include <stdbool.h>

static inline uint32_t rounded_up(uint32_t size, uint32_t unit) {
  return (size + unit - 1U) / unit;
}

static inline uint32_t reduce_factor(uint32_t w, uint32_t h, uint32_t max_w,
                                     uint32_t max_h) {
  if (!w || !h || w > 8192 || h > 8192 || w * h > 32U * 1024U * 1024U ||
      !max_w || !max_h || max_w > GEMOS_CANVAS_MAX_WIDTH || max_h > GEMOS_CANVAS_MAX_HEIGHT)
    return 0;
  for (uint32_t scale = 1; scale <= 8; scale *= 2)
    if (rounded_up(w, scale) <= max_w && rounded_up(h, scale) <= max_h) return scale;
  return 0;
}

typedef int (*inflate_input_t)(void *ctx);
typedef bool (*inflate_output_t)(void *ctx, uint8_t byte);

/* One zlib stream, with an exact end-of-input and verified Adler-32. */
int inflate_zlib(inflate_input_t input, void *src, inflate_output_t output, void *dst);

#endif
