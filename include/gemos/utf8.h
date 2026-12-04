#ifndef GEMOS_UTF8_H
#define GEMOS_UTF8_H

#include <stddef.h>
#include <stdint.h>

#define GEMOS_REPLACEMENT 0xfffdU

static inline unsigned gemos_utf8_length(uint8_t lead) {
  if (lead < 0x80) return 1;
  if (lead >= 0xc2 && lead <= 0xdf) return 2;
  if (lead >= 0xe0 && lead <= 0xef) return 3;
  if (lead >= 0xf0 && lead <= 0xf4) return 4;
  return 0;
}

/* Return zero for an invalid or incomplete sequence. */
static inline size_t gemos_utf8_decode(const char *text, size_t bytes, uint32_t *cp) {
  if (!bytes) return 0;
  uint8_t first = (uint8_t)text[0];
  if (first < 0x80) {
    *cp = first;
    return 1;
  }
  unsigned n = gemos_utf8_length(first);
  if (!n || n > bytes) return 0;
  uint32_t value = first & (0x7fU >> n);
  for (unsigned i = 1; i < n; ++i) {
    uint8_t c = (uint8_t)text[i];
    if ((c & 0xc0U) != 0x80U) return 0;
    value = (value << 6) | (c & 0x3fU);
  }
  if (value < (n == 2 ? 0x80U : n == 3 ? 0x800U : 0x10000U) ||
      value > 0x10ffffU || (value >= 0xd800U && value <= 0xdfffU)) return 0;
  *cp = value;
  return n;
}

/* Malformed input advances by one byte and displays a replacement glyph. */
static inline size_t gemos_utf8_next(const char *text, size_t bytes, uint32_t *cp) {
  size_t n = gemos_utf8_decode(text, bytes, cp);
  if (!n && bytes) {
    *cp = GEMOS_REPLACEMENT;
    return 1;
  }
  return n;
}

static inline uint32_t gemos_utf8_znext(const char **text) {
  const char *p = *text;
  if ((uint8_t)*p < 0x80) {
    if (*p) ++*text;
    return (uint8_t)*p;
  }
  size_t n = 1;
  while (n < 4 && p[n] && ((uint8_t)p[n] & 0xc0U) == 0x80U) ++n;
  uint32_t cp;
  *text += gemos_utf8_next(p, n, &cp);
  return cp;
}

static inline size_t gemos_utf8_prev(const char *text, size_t at) {
  if (!at) return 0;
  size_t start = at - 1;
  while (start && at - start < 4 && ((uint8_t)text[start] & 0xc0U) == 0x80U)
    --start;
  uint32_t cp;
  return gemos_utf8_decode(text + start, at - start, &cp) == at - start
      ? start : at - 1;
}

static inline size_t gemos_utf8_prefix(const char *text, size_t bytes, size_t limit) {
  if (bytes <= limit) return bytes;
  size_t at = 0;
  while (at < limit) {
    uint32_t cp;
    size_t n = gemos_utf8_next(text + at, bytes - at, &cp);
    if (n > limit - at) break;
    at += n;
  }
  return at;
}

static inline size_t gemos_utf8_count(const char *text, size_t bytes) {
  size_t cells = 0;
  while (bytes) {
    uint32_t cp;
    size_t n = gemos_utf8_next(text, bytes, &cp);
    text += n;
    bytes -= n;
    ++cells;
  }
  return cells;
}

static inline size_t gemos_utf8_encode(uint32_t cp, char out[4]) {
  if (cp < 0x80) {
    out[0] = (char)cp;
    return 1;
  }
  if (cp >= 0xd800U && cp <= 0xdfffU) return 0;
  unsigned n = cp < 0x800U ? 2 : cp < 0x10000U ? 3 : cp <= 0x10ffffU ? 4 : 0;
  if (!n) return 0;
  for (unsigned i = n - 1; i; --i) {
    out[i] = (char)(0x80U | (cp & 0x3fU));
    cp >>= 6;
  }
  out[0] = (char)(((0xffU << (8U - n)) & 0xffU) | cp);
  return n;
}

static inline int gemos_utf8_printable(uint32_t cp) {
  return (cp >= 0x20 && cp <= 0x7e) || (cp >= 0xa0 && cp <= 0x10ffff);
}

static inline int gemos_utf8_valid(const char *text, size_t bytes) {
  while (bytes != 0) {
    uint32_t cp;
    size_t n = gemos_utf8_decode(text, bytes, &cp);
    if (!n) return 0;
    text += n;
    bytes -= n;
  }
  return 1;
}

#endif
