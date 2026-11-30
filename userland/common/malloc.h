#ifndef GEMOS_USER_MALLOC_H
#define GEMOS_USER_MALLOC_H

/*
 * Memory for programs (userland/common/malloc.c) on the heap that
 * SYS_memory grows and shrinks (include/gemos/memory_abi.h). Blocks are
 * aligned to 16 bytes; aligned_alloc takes any power of two. NULL when the
 * system has no more RAM to give. One program, one thread: not reentrant.
 */

#include <stddef.h>

void *malloc(size_t size);
void *calloc(size_t count, size_t size);
void *realloc(void *pointer, size_t size);
void *aligned_alloc(size_t alignment, size_t size);
void free(void *pointer);

/* Bytes the allocator holds for the program (blocks in use, with their
 * headers) and bytes it took from the system. */
size_t malloc_used(void);
size_t malloc_heap_size(void);

#endif /* GEMOS_USER_MALLOC_H */
