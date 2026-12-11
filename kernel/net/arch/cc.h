#ifndef GEMOS_LWIP_CC_H
#define GEMOS_LWIP_CC_H

#include <stdint.h>
typedef intptr_t ptrdiff_t;

#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_LIMITS_H 1
#define LWIP_NO_CTYPE_H 1
#define INT_MAX __INT_MAX__
#define LWIP_PLATFORM_DIAG(args) do { } while (0)
void gemos_lwip_assert(const char *message) __attribute__((noreturn));
#define LWIP_PLATFORM_ASSERT(message) gemos_lwip_assert(message)
uint32_t gemos_lwip_random(void);
#define LWIP_RAND() gemos_lwip_random()

#endif
