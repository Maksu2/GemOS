#ifndef GEMOS_MEMORY_ABI_H
#define GEMOS_MEMORY_ABI_H

#include <stdint.h>

/*
 * A program's heap (SYS_memory): pages of RAM right after the program, from
 * base (the program's last segment, rounded up to a page) towards the
 * stack. The allocators of the SDKs (malloc in userland/common/malloc.c,
 * Rust's GlobalAlloc in the SDK) grow and shrink it; a program may also use
 * it directly.
 *
 *   SYS_memory(size, gemos_memory_t *info): the heap gets size bytes,
 *   rounded up to whole pages: new pages are zeroed, pages past the new end
 *   go back to the system. GEMOS_MEMORY_QUERY changes nothing. info (NULL
 *   for none) gets the state afterwards. GEMOS_ERR_TOO_BIG above limit,
 *   GEMOS_ERR_NOMEM when the RAM would run out (GemOS keeps some for
 *   itself and for other programs); the heap then stays as it was.
 */
#define GEMOS_MEMORY_QUERY 0xFFFFFFFFU

typedef struct {
  uint32_t base;      /* the heap's first byte */
  uint32_t size;      /* bytes in the heap now (whole pages) */
  uint32_t limit;     /* the most size can be */
  uint32_t free_kb;   /* RAM programs can still get, in KB */
  uint32_t total_kb;  /* RAM for programs, in KB */
} gemos_memory_t;

#endif /* GEMOS_MEMORY_ABI_H */
