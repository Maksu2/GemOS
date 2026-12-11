#ifndef GEMOS_LWIP_STDLIB_H
#define GEMOS_LWIP_STDLIB_H
/* lwIP's netif_find reads only the single-digit interface suffix. */
static inline int atoi(const char *text) {
  unsigned value = 0;
  while (*text >= '0' && *text <= '9') {
    if (value > 214748364U ||
        (value == 214748364U && *text > '7')) return 0;
    value = value * 10U + (unsigned)(*text++ - '0');
  }
  return (int)value;
}
#endif
