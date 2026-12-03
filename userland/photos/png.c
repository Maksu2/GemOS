#include "codec.h"
#include "../common/malloc.h"
#include <string.h>

#define TAG(a,b,c,d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (c) << 8 | (d))
#define IHDR TAG('I','H','D','R')
#define PLTE TAG('P','L','T','E')
#define IDAT TAG('I','D','A','T')
#define IEND TAG('I','E','N','D')
#define TRNS TAG('t','R','N','S')

static const uint8_t signature[8] = {137, 80, 78, 71, 13, 10, 26, 10};
static uint32_t crc_table[256];
static bool crc_ready;

typedef struct {
  const uint8_t *file;
  size_t cursor, stop, pos, end;
} chunks_t;

typedef struct {
  gemos_surface_t image;
  uint32_t width, height, type, depth, channels, scale, interlace;
  uint32_t palette[256];
  uint8_t opacity[256];
  uint32_t colors;
  uint16_t transparent[3];
  bool has_transparent;
  uint32_t pass, x0, y0, dx, dy, pass_width, pass_height;
  uint32_t row_bytes, filter_bytes, row, at;
  uint8_t filter, *prior, *current;
  bool ended;
} png_t;

static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)be16(p) << 16 | be16(p + 2); }
static void write32(uint8_t *p, uint32_t n) {
  p[0] = (uint8_t)(n >> 24); p[1] = (uint8_t)(n >> 16);
  p[2] = (uint8_t)(n >> 8); p[3] = (uint8_t)n;
}

static uint32_t crc32(const uint8_t *p, size_t n) {
  if (!crc_ready) {
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (unsigned b = 0; b < 8; ++b) c = c & 1 ? (c >> 1) ^ 0xedb88320U : c >> 1;
      crc_table[i] = c;
    }
    crc_ready = true;
  }
  uint32_t crc = UINT32_MAX;
  for (size_t i = 0; i < n; ++i) crc = crc_table[(crc ^ p[i]) & 255U] ^ (crc >> 8);
  return ~crc;
}

static uint32_t color(uint8_t red, uint8_t green, uint8_t blue) {
  return (uint32_t)red << 16 | (uint32_t)green << 8 | blue;
}

static bool header(png_t *png, const uint8_t *data) {
  png->width = be32(data);
  png->height = be32(data + 4);
  png->depth = data[8];
  png->type = data[9];
  png->interlace = data[12];
  if (data[10] || data[11] || png->interlace > 1) return false;
  switch (png->type) {
  case 0:
    png->channels = 1;
    return png->depth == 1 || png->depth == 2 || png->depth == 4 || png->depth == 8 || png->depth == 16;
  case 3:
    png->channels = 1;
    return png->depth == 1 || png->depth == 2 || png->depth == 4 || png->depth == 8;
  case 2: png->channels = 3; break;
  case 4: png->channels = 2; break;
  case 6: png->channels = 4; break;
  default: return false;
  }
  return png->depth == 8 || png->depth == 16;
}

static bool transparent(png_t *png, const uint8_t *data, uint32_t size) {
  if (png->has_transparent) return false;
  png->has_transparent = true;
  if (png->type == 3) {
    if (size > png->colors || !size) return false;
    memcpy(png->opacity, data, size);
    return true;
  }
  if ((png->type == 0 && size != 2) || (png->type == 2 && size != 6) ||
      (png->type != 0 && png->type != 2)) return false;
  for (uint32_t i = 0; i < size / 2; ++i) {
    png->transparent[i] = be16(data + i * 2);
    if (png->transparent[i] >= (1U << png->depth)) return false;
  }
  return true;
}

static bool parse(const uint8_t *file, size_t length, png_t *png, chunks_t *chunks) {
  if (length < 8 || memcmp(file, signature, 8)) return false;
  bool idat_seen = false, idat_closed = false;
  memset(png->opacity, 255, sizeof(png->opacity));
  chunks->file = file;
  for (size_t pos = 8; length - pos >= 12;) {
    const uint8_t *p = file + pos;
    uint32_t size = be32(p);
    if (size > 0x7fffffffU || size > length - pos - 12U ||
        crc32(p + 4, size + 4U) != be32(p + 8 + size)) return false;
    uint32_t type = be32(p + 4);
    const uint8_t *data = p + 8;
    if (pos == 8 && type != IHDR) return false;
    if (idat_seen && type != IDAT) idat_closed = true;
    switch (type) {
    case IHDR:
      if (pos != 8 || size != 13 || !header(png, data)) return false;
      break;
    case PLTE:
      if (idat_seen || png->has_transparent || png->colors || !size ||
          size % 3 || size > 768 || png->type == 0 || png->type == 4) return false;
      png->colors = size / 3;
      if (png->type == 3 && png->colors > (1U << png->depth)) return false;
      for (uint32_t i = 0; i < png->colors; ++i)
        png->palette[i] = color(data[i * 3], data[i * 3 + 1], data[i * 3 + 2]);
      break;
    case TRNS:
      if (idat_seen || !transparent(png, data, size)) return false;
      break;
    case IDAT:
      if (idat_closed || (png->type == 3 && !png->colors)) return false;
      if (!idat_seen) chunks->cursor = pos;
      idat_seen = true;
      chunks->stop = pos + 12 + size;
      break;
    case IEND: return idat_seen && size == 0 && pos + 12 == length;
    default:
      if (!(type & 0x20000000U)) return false; /* unknown critical chunk */
      break;
    }
    pos += 12U + size;
  }
  return false;
}

static int next_idat(void *context) {
  chunks_t *chunk = context;
  while (chunk->pos == chunk->end) {
    if (chunk->cursor == chunk->stop) return -1;
    uint32_t size = be32(chunk->file + chunk->cursor);
    chunk->pos = chunk->cursor + 8;
    chunk->end = chunk->pos + size;
    chunk->cursor = chunk->end + 4;
  }
  return chunk->file[chunk->pos++];
}

static void next_pass(png_t *png) {
  static const uint8_t adam7[][4] = {
    {0,0,8,8}, {4,0,8,8}, {0,4,4,8}, {2,0,4,4}, {0,2,2,4}, {1,0,2,2}, {0,1,1,2},
  };
  static const uint8_t plain[] = {0,0,1,1};
  do {
    if (png->pass == (png->interlace ? 7U : 1U)) {
      png->ended = true;
      return;
    }
    const uint8_t *pass = png->interlace ? adam7[png->pass] : plain;
    ++png->pass;
    png->x0 = pass[0]; png->y0 = pass[1]; png->dx = pass[2]; png->dy = pass[3];
  } while (png->x0 >= png->width || png->y0 >= png->height);
  png->pass_width = rounded_up(png->width - png->x0, png->dx);
  png->pass_height = rounded_up(png->height - png->y0, png->dy);
  png->row_bytes = rounded_up(png->pass_width * png->channels * png->depth, 8);
  png->row = png->at = 0;
  memset(png->prior, 0, png->row_bytes);
}

static int magnitude(int n) { return n < 0 ? -n : n; }

static uint8_t paeth(uint8_t a, uint8_t b, uint8_t c) {
  int p = a + b - c;
  int da = magnitude(p - a), db = magnitude(p - b), dc = magnitude(p - c);
  return da <= db && da <= dc ? a : db <= dc ? b : c;
}

static uint32_t sample(const png_t *png, uint32_t index) {
  const uint8_t *data = png->current;
  if (png->depth == 16) return be16(data + index * 2);
  if (png->depth == 8) return data[index];
  uint32_t bit = index * png->depth;
  return data[bit / 8] >> (8 - png->depth - bit % 8) & ((1U << png->depth) - 1U);
}

static uint8_t to_byte(uint32_t sample, uint32_t depth) {
  if (depth >= 8) return (uint8_t)(sample >> (depth - 8));
  return (uint8_t)(sample * (255U / ((1U << depth) - 1U)));
}

static uint8_t on_white(uint8_t v, uint8_t alpha) {
  return (uint8_t)((v * alpha + 255U * (255U - alpha) + 127U) / 255U);
}

static bool draw_row(png_t *png) {
  uint32_t y = png->y0 + png->row * png->dy;
  bool keep_y = (y & (png->scale - 1U)) == 0;
  if (!keep_y && png->type != 3) return true;
  uint32_t *dst = png->image.pixels + (y / png->scale) * png->image.stride;
  for (uint32_t px = 0; px < png->pass_width; ++px) {
    uint32_t x = png->x0 + px * png->dx;
    uint8_t a = 255, r, g, b;
    uint32_t at = px * png->channels;
    if (png->type == 3) {
      uint32_t index = sample(png, at);
      if (index >= png->colors) return false;
      if (!keep_y || (x & (png->scale - 1U))) continue;
      uint32_t entry = png->palette[index];
      r = (uint8_t)(entry >> 16); g = (uint8_t)(entry >> 8); b = (uint8_t)entry;
      a = png->opacity[index];
    } else {
      if (x & (png->scale - 1U)) continue;
      uint32_t first = sample(png, at);
      r = to_byte(first, png->depth);
      if (png->type == 0 || png->type == 4) {
        g = b = r;
        if (png->type == 4) a = to_byte(sample(png, at + 1), png->depth);
        else if (png->has_transparent && first == png->transparent[0]) a = 0;
      } else {
        uint32_t second = sample(png, at + 1), third = sample(png, at + 2);
        g = to_byte(second, png->depth); b = to_byte(third, png->depth);
        if (png->type == 6) a = to_byte(sample(png, at + 3), png->depth);
        else if (png->has_transparent && first == png->transparent[0] &&
                 second == png->transparent[1] && third == png->transparent[2]) a = 0;
      }
    }
    dst[x / png->scale] = color(on_white(r, a), on_white(g, a), on_white(b, a));
  }
  return true;
}

static bool emit_png(void *context, uint8_t value) {
  png_t *png = context;
  if (png->ended) return false;
  if (png->at == 0) {
    if (value > 4) return false;
    png->filter = value;
  } else {
    uint32_t i = png->at - 1;
    uint8_t up = png->prior[i], left = 0, corner = 0;
    if (i >= png->filter_bytes) {
      left = png->current[i - png->filter_bytes];
      corner = png->prior[i - png->filter_bytes];
    }
    switch (png->filter) {
    case 1: value = (uint8_t)(value + left); break;
    case 2: value = (uint8_t)(value + up); break;
    case 3: value = (uint8_t)(value + ((up + left) >> 1)); break;
    case 4: value = (uint8_t)(value + paeth(left, up, corner)); break;
    }
    png->current[i] = value;
  }
  if (++png->at == png->row_bytes + 1) {
    if (!draw_row(png)) return false;
    uint8_t *swap = png->prior;
    png->prior = png->current;
    png->current = swap;
    png->at = 0;
    if (++png->row == png->pass_height) next_pass(png);
  }
  return true;
}

int32_t gemos_png_decode(const uint8_t *bytes, size_t length, uint32_t max_width,
                         uint32_t max_height, gemos_surface_t *out) {
  if (!bytes || !out) return GEMOS_ERR_INVAL;
  png_t png = {0};
  chunks_t chunks = {0};
  if (!parse(bytes, length, &png, &chunks)) return GEMOS_ERR_FORMAT;
  png.scale = reduce_factor(png.width, png.height, max_width, max_height);
  if (!png.scale) return GEMOS_ERR_TOO_BIG;
  uint32_t width = rounded_up(png.width, png.scale), height = rounded_up(png.height, png.scale);
  uint32_t row_cap = rounded_up(png.width * png.channels * png.depth, 8);
  uint8_t *rows = malloc(2 * row_cap);
  uint32_t *pixels = malloc(width * height * sizeof(*pixels));
  if (!rows || !pixels) { free(rows); free(pixels); return GEMOS_ERR_NOMEM; }
  png.prior = rows;
  png.current = rows + row_cap;
  png.image = (gemos_surface_t){pixels, (int32_t)width, (int32_t)height, (int32_t)width};
  png.filter_bytes = rounded_up(png.channels * png.depth, 8);
  next_pass(&png);
  int result = inflate_zlib(next_idat, &chunks, emit_png, &png);
  free(rows);
  if (result != GEMOS_OK || !png.ended) {
    free(pixels);
    return result == GEMOS_OK ? GEMOS_ERR_FORMAT : result;
  }
  *out = png.image;
  return GEMOS_OK;
}

typedef struct { uint8_t *at; uint32_t remaining, block, a, b; } stored_writer_t;

static void stored_byte(stored_writer_t *writer, uint8_t value) {
  if (!writer->block) {
    uint32_t count = writer->remaining > 65535U ? 65535U : writer->remaining;
    uint32_t inverse = count ^ 0xffffU;
    *writer->at++ = count == writer->remaining;
    *writer->at++ = (uint8_t)count; *writer->at++ = (uint8_t)(count >> 8);
    *writer->at++ = (uint8_t)inverse; *writer->at++ = (uint8_t)(inverse >> 8);
    writer->block = count;
  }
  *writer->at++ = value;
  --writer->block;
  --writer->remaining;
  writer->a += value;
  if (writer->a >= 65521U) writer->a -= 65521U;
  writer->b += writer->a;
  if (writer->b >= 65521U) writer->b -= 65521U;
}

static void write_chunk(uint8_t *chunk, uint32_t tag, uint32_t size) {
  write32(chunk, size);
  write32(chunk + 4, tag);
  write32(chunk + 8 + size, crc32(chunk + 4, 4 + size));
}

int32_t gemos_png_encode(const gemos_surface_t *image, uint8_t **bytes, size_t *length) {
  if (!image || !image->pixels || !bytes || !length || image->width <= 0 ||
      (uint32_t)image->width > GEMOS_CANVAS_MAX_WIDTH || image->height <= 0 ||
      (uint32_t)image->height > GEMOS_CANVAS_MAX_HEIGHT || image->stride < image->width ||
      (uint32_t)image->stride > GEMOS_CANVAS_MAX_WIDTH) return GEMOS_ERR_INVAL;
  uint32_t raw = ((uint32_t)image->width * 3 + 1) * (uint32_t)image->height;
  uint32_t zbytes = 2 + raw + rounded_up(raw, 65535) * 5 + 4;
  uint32_t total = 8 + 25 + 12 + zbytes + 12;
  uint8_t *file = malloc(total);
  if (!file) return GEMOS_ERR_NOMEM;
  memcpy(file, signature, 8);
  uint8_t *ihdr = file + 8;
  write32(ihdr + 8, (uint32_t)image->width);
  write32(ihdr + 12, (uint32_t)image->height);
  ihdr[16] = 8; ihdr[17] = 2;
  ihdr[18] = ihdr[19] = ihdr[20] = 0;
  write_chunk(ihdr, IHDR, 13);
  uint8_t *idat = ihdr + 25;
  idat[8] = 0x78; idat[9] = 0x01;
  stored_writer_t writer = {.at = idat + 10, .remaining = raw, .a = 1};
  for (int32_t y = 0; y < image->height; ++y) {
    stored_byte(&writer, 0);
    const uint32_t *row = image->pixels + y * image->stride;
    for (int32_t x = 0; x < image->width; ++x) {
      stored_byte(&writer, (uint8_t)(row[x] >> 16));
      stored_byte(&writer, (uint8_t)(row[x] >> 8));
      stored_byte(&writer, (uint8_t)row[x]);
    }
  }
  write32(writer.at, writer.b << 16 | writer.a);
  write_chunk(idat, IDAT, zbytes);
  write_chunk(idat + 12 + zbytes, IEND, 0);
  *bytes = file;
  *length = total;
  return GEMOS_OK;
}
