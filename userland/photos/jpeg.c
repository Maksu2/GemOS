#include "codec.h"
#include "jpeg_basis.h"
#include "../common/malloc.h"
#include <string.h>

enum { SOF0 = 0xc0, DHT = 0xc4, SOI = 0xd8, EOI = 0xd9,
       SOS = 0xda, DQT = 0xdb, DRI = 0xdd, APP14 = 0xee };

static const uint8_t zigzag[64] = {
  0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,
  12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,
  35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,
  58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63,
};

typedef struct {
  uint8_t count[16], values[256];
  bool set;
} table_t;

typedef struct {
  uint8_t id, horiz, vert, quant, dc, ac;
  bool decoded;
  uint32_t stride;
  uint8_t *pixels;
  int32_t predictor;
} component_t;

typedef struct {
  const uint8_t *bytes;
  size_t length, pos;
  uint32_t width, height, scale, step, count, max_h, max_v, cols, rows, restart;
  int adobe;
  bool frame, quant_set[4];
  uint8_t quant[4][64];
  table_t tables[2][4];
  component_t components[3];
  uint32_t entropy, left;
  bool invalid;
} jpeg_t;

static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

static int marker(jpeg_t *jpg) {
  if (jpg->pos >= jpg->length || jpg->bytes[jpg->pos++] != 0xff) return -1;
  while (jpg->pos < jpg->length && jpg->bytes[jpg->pos] == 0xff) ++jpg->pos;
  if (jpg->pos == jpg->length || !jpg->bytes[jpg->pos]) return -1;
  return jpg->bytes[jpg->pos++];
}

static const uint8_t *segment(jpeg_t *jpg, uint32_t *size) {
  if (jpg->length - jpg->pos < 2) return NULL;
  uint32_t n = be16(jpg->bytes + jpg->pos);
  if (n < 2 || n > jpg->length - jpg->pos) return NULL;
  const uint8_t *data = jpg->bytes + jpg->pos + 2;
  jpg->pos += n;
  *size = n - 2;
  return data;
}

static bool quantization(jpeg_t *jpg, const uint8_t *data, uint32_t size) {
  if (!size || size % 65U) return false;
  for (uint32_t at = 0; at < size; at += 65) {
    uint32_t id = data[at]; /* baseline uses 8-bit entries */
    if (id >= 4) return false;
    for (uint32_t i = 0; i < 64; ++i) {
      uint8_t q = data[at + i + 1];
      if (!q) return false;
      jpg->quant[id][zigzag[i]] = q;
    }
    jpg->quant_set[id] = true;
  }
  return true;
}

static bool huffman(jpeg_t *jpg, const uint8_t *data, uint32_t size) {
  if (!size) return false;
  for (uint32_t at = 0; at < size;) {
    if (size - at < 17) return false;
    uint8_t info = data[at++];
    uint32_t kind = info >> 4, id = info & 15U;
    if (kind > 1 || id >= 4) return false;
    table_t *table = &jpg->tables[kind][id];
    uint32_t count = 0;
    int room = 1;
    for (uint32_t i = 0; i < 16; ++i) {
      uint8_t n = data[at++];
      table->count[i] = n;
      count += n;
      room = room * 2 - n;
      if (room <= 0) return false; /* all-ones codes are reserved */
    }
    if (count == 0 || count > 256 || count > size - at) return false;
    for (uint32_t i = 0; i < count; ++i) {
      uint8_t symbol = data[at++];
      if ((!kind && symbol > 11) ||
          (kind && ((symbol & 15U) > 10 ||
                    (!(symbol & 15U) && symbol != 0 && symbol != 0xf0)))) return false;
      table->values[i] = symbol;
    }
    table->set = true;
  }
  return true;
}

static component_t *by_id(jpeg_t *jpg, uint8_t id) {
  for (uint32_t i = 0; i < jpg->count; ++i)
    if (jpg->components[i].id == id) return &jpg->components[i];
  return NULL;
}

static int frame(jpeg_t *jpg, const uint8_t *data, uint32_t size,
                 uint32_t max_width, uint32_t max_height) {
  if (jpg->frame || size < 6 || data[0] != 8) return GEMOS_ERR_FORMAT;
  jpg->height = be16(data + 1);
  jpg->width = be16(data + 3);
  jpg->count = data[5];
  if ((jpg->count != 1 && jpg->count != 3) || size != 6 + 3 * jpg->count)
    return GEMOS_ERR_FORMAT;
  jpg->scale = reduce_factor(jpg->width, jpg->height, max_width, max_height);
  if (!jpg->scale) return GEMOS_ERR_TOO_BIG;
  jpg->step = 8 / jpg->scale;
  uint32_t blocks = 0;
  for (uint32_t i = 0; i < jpg->count; ++i) {
    component_t *c = &jpg->components[i];
    c->id = data[6 + 3 * i];
    uint8_t sampling = data[7 + 3 * i];
    c->horiz = sampling >> 4;
    c->vert = sampling & 15U;
    c->quant = data[8 + 3 * i];
    if (!c->horiz || c->horiz > 4 || !c->vert || c->vert > 4 || c->quant >= 4)
      return GEMOS_ERR_FORMAT;
    for (uint32_t j = 0; j < i; ++j)
      if (c->id == jpg->components[j].id) return GEMOS_ERR_FORMAT;
    blocks += c->horiz * c->vert;
    if (c->horiz > jpg->max_h) jpg->max_h = c->horiz;
    if (c->vert > jpg->max_v) jpg->max_v = c->vert;
  }
  if (blocks > 10) return GEMOS_ERR_FORMAT;
  jpg->cols = rounded_up(jpg->width, 8 * jpg->max_h);
  jpg->rows = rounded_up(jpg->height, 8 * jpg->max_v);
  for (uint32_t i = 0; i < jpg->count; ++i) {
    component_t *c = &jpg->components[i];
    c->stride = jpg->cols * c->horiz * jpg->step;
    uint32_t rows = jpg->rows * c->vert * jpg->step;
    c->pixels = malloc(c->stride * rows);
    if (!c->pixels) return GEMOS_ERR_NOMEM;
  }
  jpg->frame = true;
  return GEMOS_OK;
}

static int entropy_byte(jpeg_t *jpg) {
  if (jpg->pos == jpg->length) return -1;
  uint8_t byte = jpg->bytes[jpg->pos++];
  if (byte != 0xff) return byte;
  if (jpg->pos < jpg->length && jpg->bytes[jpg->pos] == 0) {
    ++jpg->pos;
    return byte;
  }
  --jpg->pos;
  return -1; /* an entropy code cannot consume a marker */
}

static uint32_t bits(jpeg_t *jpg, uint32_t count) {
  uint32_t result = 0;
  for (uint32_t i = 0; i < count; ++i) {
    if (!jpg->left) {
      int byte = entropy_byte(jpg);
      if (byte < 0) { jpg->invalid = true; return 0; }
      jpg->entropy = (uint32_t)byte;
      jpg->left = 8;
    }
    result = (result << 1) | (jpg->entropy >> --jpg->left & 1U);
  }
  return result;
}

static int symbol(jpeg_t *jpg, const table_t *table) {
  uint32_t code = 0, first = 0, index = 0;
  for (uint32_t i = 0; i < 16; ++i) {
    code = 2 * code + bits(jpg, 1);
    if (jpg->invalid) break;
    uint32_t count = table->count[i];
    if (code - first < count) return table->values[index + code - first];
    first = (first + count) * 2;
    index += count;
  }
  return -1;
}

static int receive(jpeg_t *jpg, uint32_t length) {
  if (!length) return 0;
  uint32_t value = bits(jpg, length);
  if (value < 1U << (length - 1)) return (int)value + 1 - (1 << length);
  return (int)value;
}

static uint8_t clamp(int32_t value) {
  return value < 0 ? 0 : value > 255 ? 255 : (uint8_t)value;
}

static void idct(const int32_t *coefficients, uint8_t *out, uint32_t stride,
                 uint32_t n, bool dc_only) {
  if (dc_only || n == 1) {
    uint8_t c = clamp(128 + ((coefficients[0] + 4) >> 3));
    for (uint32_t y = 0; y < n; ++y) memset(out + y * stride, c, n);
    return;
  }
  const int16_t (*basis)[8] = n == 8 ? basis_1 : n == 4 ? basis_2 : n == 2 ? basis_4 : basis_8;
  int32_t horiz[8][8];
  for (uint32_t v = 0; v < 8; ++v) {
    for (uint32_t x = 0; x < n; ++x) {
      int64_t sum = 0;
      for (uint32_t u = 0; u < 8; ++u) sum += (int64_t)coefficients[v * 8 + u] * basis[x][u];
      /* Retain six fractional bits until the vertical pass. */
      horiz[v][x] = (int32_t)((sum + 64) >> 7);
    }
  }
  for (uint32_t y = 0; y < n; ++y) {
    for (uint32_t x = 0; x < n; ++x) {
      int64_t sum = 0;
      for (uint32_t v = 0; v < 8; ++v) sum += (int64_t)horiz[v][x] * basis[y][v];
      out[y * stride + x] = clamp(128 + (int32_t)((sum + 262144) >> 19));
    }
  }
}

static bool block(jpeg_t *jpg, component_t *c, uint32_t bx, uint32_t by) {
  const uint8_t *quant = jpg->quant[c->quant];
  int32_t matrix[64] = {0};
  int n = symbol(jpg, &jpg->tables[0][c->dc]);
  if (n < 0) return false;
  c->predictor += receive(jpg, (uint32_t)n);
  if (jpg->invalid || c->predictor < -2047 || c->predictor > 2047) return false;
  matrix[0] = c->predictor * quant[0];
  bool dc_only = true;
  for (uint32_t i = 1; i < 64;) {
    int packed = symbol(jpg, &jpg->tables[1][c->ac]);
    if (packed < 0) return false;
    if (!packed) break; /* end of block */
    if (packed == 0xf0) {
      i += 16;
      if (i > 64) return false;
      continue;
    }
    i += (uint32_t)packed >> 4;
    if (i >= 64) return false;
    uint32_t at = zigzag[i++];
    int value = receive(jpg, (uint32_t)packed & 15U);
    if (jpg->invalid) return false;
    matrix[at] = value * quant[at];
    dc_only = false;
  }
  uint8_t *dst = c->pixels + by * jpg->step * c->stride + bx * jpg->step;
  idct(matrix, dst, c->stride, jpg->step, dc_only);
  return true;
}

static bool align(jpeg_t *jpg) {
  uint32_t mask = (1U << jpg->left) - 1U;
  jpg->left = 0;
  return (jpg->entropy & mask) == mask;
}

static bool scan(jpeg_t *jpg, const uint8_t *data, uint32_t size) {
  if (!jpg->frame || !size) return false;
  uint32_t count = data[0];
  if (!count || count > jpg->count || size != 4 + 2 * count ||
      data[1 + 2 * count] != 0 || data[2 + 2 * count] != 63 || data[3 + 2 * count])
    return false;
  component_t *group[3];
  for (uint32_t i = 0; i < count; ++i) {
    component_t *c = by_id(jpg, data[1 + 2 * i]);
    uint8_t ids = data[2 + 2 * i];
    if (!c || c->decoded || (ids >> 4) >= 4 || (ids & 15U) >= 4 ||
        !jpg->quant_set[c->quant] || !jpg->tables[0][ids >> 4].set ||
        !jpg->tables[1][ids & 15U].set) return false;
    for (uint32_t j = 0; j < i; ++j) if (group[j] == c) return false;
    c->dc = ids >> 4; c->ac = ids & 15U;
    c->predictor = 0;
    group[i] = c;
  }
  uint32_t cols = jpg->cols, rows = jpg->rows;
  if (count == 1) {
    cols = rounded_up(jpg->width * group[0]->horiz, 8 * jpg->max_h);
    rows = rounded_up(jpg->height * group[0]->vert, 8 * jpg->max_v);
  }
  uint32_t interval = 0, restart = 0;
  jpg->left = 0;
  for (uint32_t y = 0; y < rows; ++y) {
    for (uint32_t x = 0; x < cols; ++x) {
      if (jpg->restart && interval == jpg->restart) {
        if (!align(jpg) || marker(jpg) != (int)(0xd0 + restart)) return false;
        restart = (restart + 1U) & 7U;
        interval = 0;
        for (uint32_t i = 0; i < count; ++i) group[i]->predictor = 0;
      }
      ++interval;
      for (uint32_t i = 0; i < count; ++i) {
        component_t *c = group[i];
        uint32_t horizontal = count == 1 ? 1 : c->horiz;
        uint32_t vertical = count == 1 ? 1 : c->vert;
        for (uint32_t v = 0; v < vertical; ++v)
          for (uint32_t h = 0; h < horizontal; ++h)
            if (!block(jpg, c, x * horizontal + h, y * vertical + v)) return false;
      }
    }
  }
  if (!align(jpg)) return false;
  for (uint32_t i = 0; i < count; ++i) group[i]->decoded = true;
  return true;
}

static uint8_t at(const jpeg_t *jpg, const component_t *c, uint32_t x, uint32_t y) {
  return c->pixels[(y * c->vert / jpg->max_v) * c->stride + x * c->horiz / jpg->max_h];
}

static int output(jpeg_t *jpg, gemos_surface_t *out) {
  if (!jpg->frame) return GEMOS_ERR_FORMAT;
  for (uint32_t i = 0; i < jpg->count; ++i)
    if (!jpg->components[i].decoded) return GEMOS_ERR_FORMAT;
  bool rgb = jpg->adobe == 0;
  component_t *a = &jpg->components[0], *b = &jpg->components[1], *c = &jpg->components[2];
  if (jpg->count == 3) {
    if (jpg->adobe > 1) return GEMOS_ERR_FORMAT;
    component_t *red = by_id(jpg, 'R'), *green = by_id(jpg, 'G'), *blue = by_id(jpg, 'B');
    if (red && green && blue) { a = red; b = green; c = blue; rgb = true; }
    if (!rgb) {
      component_t *y = by_id(jpg, 1), *cb = by_id(jpg, 2), *cr = by_id(jpg, 3);
      if (y && cb && cr) { a = y; b = cb; c = cr; }
    }
  }
  uint32_t width = rounded_up(jpg->width, jpg->scale);
  uint32_t height = rounded_up(jpg->height, jpg->scale);
  uint32_t *pixels = malloc(width * height * sizeof(*pixels));
  if (!pixels) return GEMOS_ERR_NOMEM;
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) {
      uint8_t first = at(jpg, a, x, y), r = first, g = first, blue = first;
      if (jpg->count == 3) {
        uint8_t second = at(jpg, b, x, y), third = at(jpg, c, x, y);
        if (rgb) { g = second; blue = third; }
        else {
          int32_t cb = (int32_t)second - 128, cr = (int32_t)third - 128;
          r = clamp(first + ((91881 * cr + 32768) >> 16));
          g = clamp(first - ((22554 * cb + 46802 * cr + 32768) >> 16));
          blue = clamp(first + ((116130 * cb + 32768) >> 16));
        }
      }
      pixels[y * width + x] = (uint32_t)r << 16 | (uint32_t)g << 8 | blue;
    }
  }
  *out = (gemos_surface_t){pixels, (int32_t)width, (int32_t)height, (int32_t)width};
  return GEMOS_OK;
}

static int decode(jpeg_t *jpg, uint32_t max_w, uint32_t max_h, gemos_surface_t *out) {
  if (marker(jpg) != SOI) return GEMOS_ERR_FORMAT;
  for (;;) {
    int tag = marker(jpg);
    if (tag == EOI) return output(jpg, out);
    if (tag < 0 || tag == SOI || tag == 1 || (tag >= 0xd0 && tag <= 0xd7))
      return GEMOS_ERR_FORMAT;
    uint32_t size;
    const uint8_t *data = segment(jpg, &size);
    if (!data) return GEMOS_ERR_FORMAT;
    switch (tag) {
    case SOF0: {
      int result = frame(jpg, data, size, max_w, max_h);
      if (result != GEMOS_OK) return result;
      break;
    }
    case DQT: if (!quantization(jpg, data, size)) return GEMOS_ERR_FORMAT; break;
    case DHT: if (!huffman(jpg, data, size)) return GEMOS_ERR_FORMAT; break;
    case DRI:
      if (size != 2) return GEMOS_ERR_FORMAT;
      jpg->restart = be16(data);
      break;
    case APP14:
      if (size >= 12 && !memcmp(data, "Adobe", 5)) jpg->adobe = data[11];
      break;
    case SOS: if (!scan(jpg, data, size)) return GEMOS_ERR_FORMAT; break;
    default:
      if ((tag < 0xe0 || tag > 0xef) && tag != 0xfe) return GEMOS_ERR_FORMAT;
      break;
    }
  }
}

int32_t gemos_jpeg_decode(const uint8_t *bytes, size_t length, uint32_t max_width,
                          uint32_t max_height, gemos_surface_t *out) {
  if (!bytes || !out) return GEMOS_ERR_INVAL;
  jpeg_t jpg = {.bytes = bytes, .length = length, .adobe = -1};
  int result = decode(&jpg, max_width, max_height, out);
  for (uint32_t i = 0; i < 3; ++i) free(jpg.components[i].pixels);
  return result;
}
