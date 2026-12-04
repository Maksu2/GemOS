#include "codec.h"
#include "../common/malloc.h"

#define MAX_BITS 15U
#define WINDOW_BYTES 32768U
#define ADLER_MOD 65521U

typedef struct {
  inflate_input_t input;
  void *src;
  inflate_output_t output;
  void *dst;
  uint8_t *window;
  uint32_t bits, count, pos, produced, a, b, distance_limit;
  bool bad;
} inflater_t;

typedef struct {
  uint16_t count[MAX_BITS + 1U];
  uint16_t symbols[288];
} huffman_t;

static uint32_t bits(inflater_t *s, uint32_t n) {
  while (s->count < n) {
    int byte = s->input(s->src);
    if (byte < 0) { s->bad = true; return 0; }
    s->bits |= (uint32_t)byte << s->count;
    s->count += 8;
  }
  uint32_t value = s->bits & ((1U << n) - 1U);
  s->bits >>= n;
  s->count -= n;
  return value;
}

static bool emit(inflater_t *s, uint8_t byte) {
  if (!s->output(s->dst, byte)) return false;
  s->window[s->pos++ & (WINDOW_BYTES - 1U)] = byte;
  ++s->produced;
  s->a += byte;
  if (s->a >= ADLER_MOD) s->a -= ADLER_MOD;
  s->b += s->a;
  if (s->b >= ADLER_MOD) s->b -= ADLER_MOD;
  return true;
}

static bool table(huffman_t *out, const uint8_t *length, uint32_t size,
                  bool allow_empty, bool allow_single) {
  for (uint32_t i = 0; i <= MAX_BITS; ++i) out->count[i] = 0;
  for (uint32_t i = 0; i < size; ++i) {
    if (length[i] > MAX_BITS) return false;
    ++out->count[length[i]];
  }
  uint32_t used = size - out->count[0];
  out->count[0] = 0;
  if (!used) return allow_empty;
  int left = 1;
  uint16_t at[MAX_BITS + 1U] = {0};
  for (uint32_t n = 1; n <= MAX_BITS; ++n) {
    left = 2 * left - out->count[n];
    if (left < 0) return false;
    if (n < MAX_BITS) at[n + 1] = at[n] + out->count[n];
  }
  if (left && (!allow_single || used != 1 || out->count[1] != 1)) return false;
  for (uint32_t i = 0; i < size; ++i)
    if (length[i]) out->symbols[at[length[i]]++] = (uint16_t)i;
  return true;
}

static int symbol(inflater_t *s, const huffman_t *table) {
  uint32_t code = 0, first = 0, index = 0;
  for (uint32_t n = 1; n <= MAX_BITS; ++n) {
    code = code * 2 + bits(s, 1);
    if (s->bad) break;
    uint32_t count = table->count[n];
    if (code - first < count) return table->symbols[index + code - first];
    first = (first + count) * 2;
    index += count;
  }
  return -1;
}

static bool fixed(huffman_t *literal, huffman_t *distance) {
  uint8_t length[288];
  for (int i = 0; i < 288; ++i)
    length[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
  if (!table(literal, length, 288, false, false)) return false;
  for (int i = 0; i < 32; ++i) length[i] = 5;
  return table(distance, length, 32, false, false);
}

static bool dynamic(inflater_t *s, huffman_t *literal, huffman_t *distance) {
  static const uint8_t order[] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
  uint8_t length[320] = {0}, code[19] = {0};
  uint32_t nl = 257 + bits(s, 5), nd = 1 + bits(s, 5), nc = 4 + bits(s, 4);
  if (s->bad || nl > 286 || nd > 32) return false;
  for (uint32_t i = 0; i < nc; ++i) code[order[i]] = (uint8_t)bits(s, 3);
  if (s->bad || !table(literal, code, 19, false, false)) return false;
  for (uint32_t i = 0; i < nl + nd;) {
    int n = symbol(s, literal);
    if (n < 0) return false;
    if (n <= 15) {
      length[i++] = (uint8_t)n;
      continue;
    }
    if (n == 16 && !i) return false;
    uint32_t repeat = n == 16 ? 3 + bits(s, 2) : n == 17 ? 3 + bits(s, 3) : 11 + bits(s, 7);
    uint8_t value = n == 16 ? length[i - 1U] : 0;
    if (s->bad || repeat > nl + nd - i) return false;
    for (uint32_t j = 0; j < repeat; ++j) length[i++] = value;
  }
  return length[256] && table(literal, length, nl, false, true) &&
         table(distance, length + nl, nd, true, true);
}

static bool compressed(inflater_t *s, uint32_t kind) {
  static const uint16_t length_base[] = {
    3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
  static const uint16_t distance_base[] = {
    1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
    1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
  huffman_t literal, distance;
  if (!(kind == 1 ? fixed(&literal, &distance) : dynamic(s, &literal, &distance)))
    return false;
  for (;;) {
    int n = symbol(s, &literal);
    if (n < 0 || n > 285) return false;
    if (n < 256) {
      if (!emit(s, (uint8_t)n)) return false;
      continue;
    }
    if (n == 256) return true;
    uint32_t code = (uint32_t)(n - 257);
    uint32_t extra = code < 8 || code == 28 ? 0 : code / 4 - 1;
    uint32_t length = length_base[code] + bits(s, extra);
    n = symbol(s, &distance);
    if (n < 0 || n >= 30) return false;
    uint32_t offset = distance_base[n] + bits(s, n < 4 ? 0 : (uint32_t)n / 2 - 1);
    if (s->bad || offset > s->produced || offset > s->distance_limit) return false;
    for (uint32_t i = 0; i < length; ++i)
      if (!emit(s, s->window[(s->pos - offset) & (WINDOW_BYTES - 1U)])) return false;
  }
}

static bool stored(inflater_t *s) {
  (void)bits(s, s->count % 8);
  uint32_t length = bits(s, 16), opposite = bits(s, 16);
  if (s->bad || (length ^ opposite) != 0xffffU) return false;
  for (uint32_t i = 0; i < length; ++i) {
    uint32_t byte = bits(s, 8);
    if (s->bad || !emit(s, (uint8_t)byte)) return false;
  }
  return true;
}

int inflate_zlib(inflate_input_t input, void *src, inflate_output_t output, void *dst) {
  int cmf = input(src), flg = input(src);
  if (cmf < 0 || flg < 0 || (cmf & 15) != 8 || cmf >> 4 > 7 ||
      (flg & 32) || (cmf * 256 + flg) % 31) return GEMOS_ERR_FORMAT;
  uint8_t *window = malloc(WINDOW_BYTES);
  if (!window) return GEMOS_ERR_NOMEM;
  inflater_t s = {.input = input, .src = src, .output = output, .dst = dst,
                  .window = window, .a = 1, .distance_limit = 256U << (cmf >> 4)};
  bool last, ok;
  do {
    last = bits(&s, 1) != 0;
    uint32_t kind = bits(&s, 2);
    ok = !s.bad && (kind == 0 ? stored(&s) : kind < 3 && compressed(&s, kind));
  } while (ok && !last);
  if (ok) {
    (void)bits(&s, s.count % 8);
    uint32_t checksum = 0;
    for (int i = 0; i < 4; ++i) checksum = (checksum << 8) | bits(&s, 8);
    ok = !s.bad && checksum == (s.b << 16 | s.a) && input(src) == -1;
  }
  free(window);
  return ok ? GEMOS_OK : GEMOS_ERR_FORMAT;
}
