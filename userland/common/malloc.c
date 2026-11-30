/*
 * malloc for GemOS programs (userland/common/malloc.h).
 *
 * The heap is one run of blocks from heap_start to heap_end, which
 * SYS_memory moves in whole pages. Every block starts with a 16-byte
 * header: its size (a multiple of 16, bit 0 set while in use), the size of
 * the block before it (0 for the first) and, while free, the links of its
 * free list. The payload follows the header, so it is aligned to 16 bytes
 * like the blocks. Free blocks are kept in 24 lists by size (the list of
 * 2^k holds blocks of 2^k to 2^(k+1) - 1 bytes); a free block always merges
 * with free neighbours, so no two free blocks are next to each other. A
 * free block at the end of the heap larger than TRIM_ABOVE goes back to
 * the system down to KEEP_AT_END.
 */

#include "malloc.h"

#include <gemos/memory_abi.h>
#include <gemos/user_api.h>
#include <stdint.h>
#include <string.h>

#define ALIGN 16U
#define HEADER 16U
#define MIN_BLOCK 32U
#define USED 1U
#define BINS 24U
#define PAGE 4096U
#define GROW_MIN (64U * 1024U)
#define TRIM_ABOVE (256U * 1024U)
#define KEEP_AT_END (64U * 1024U)
#define LARGEST (0x7FFFFFFFU - 4U * PAGE)

typedef struct block {
  uint32_t size;      /* with USED */
  uint32_t prev_size; /* 0: the first block */
  struct block *next_free;
  struct block *prev_free;
} block_t;

_Static_assert(sizeof(block_t) == HEADER, "block header size");

static uintptr_t heap_base;  /* SYS_memory's base */
static uintptr_t heap_start; /* the first block */
static uintptr_t heap_end;   /* the end of the last block */
static uint32_t last_size;   /* the size of the block that ends there */
static block_t *bins[BINS];
static size_t used_bytes;
static int ready;

static uint32_t block_size(const block_t *block) { return block->size & ~USED; }

static int block_used(const block_t *block) { return (block->size & USED) != 0; }

static block_t *block_next(block_t *block) {
  uintptr_t next = (uintptr_t)block + block_size(block);

  return next < heap_end ? (block_t *)next : NULL;
}

static block_t *block_prev(block_t *block) {
  return block->prev_size != 0
             ? (block_t *)((uintptr_t)block - block->prev_size)
             : NULL;
}

static _Noreturn void heap_broken(const char *what) {
  static const char prefix[] = "[MALLOC] Heap damaged: ";

  gemos_debug_write(prefix, sizeof(prefix) - 1U);
  gemos_debug_write(what, strlen(what));
  gemos_debug_write("\n", 1);
  gemos_exit(134);
}

static uint32_t bin_of(uint32_t size) {
  uint32_t bin = 0;

  size >>= 6; /* 32..63 bytes: list 0 */
  while (size != 0U && bin < BINS - 1U) {
    size >>= 1;
    bin++;
  }
  return bin;
}

static void bin_insert(block_t *block) {
  uint32_t bin = bin_of(block_size(block));

  block->prev_free = NULL;
  block->next_free = bins[bin];
  if (bins[bin] != NULL) {
    bins[bin]->prev_free = block;
  }
  bins[bin] = block;
}

static void bin_remove(block_t *block) {
  if (block->prev_free != NULL) {
    block->prev_free->next_free = block->next_free;
  } else {
    bins[bin_of(block_size(block))] = block->next_free;
  }
  if (block->next_free != NULL) {
    block->next_free->prev_free = block->prev_free;
  }
}

/* The block after this one learns its new size. */
static void block_set_size(block_t *block, uint32_t size, uint32_t used) {
  block_t *next;

  block->size = size | used;
  next = block_next(block);
  if (next != NULL) {
    next->prev_size = size;
  } else {
    last_size = size;
  }
}

/* A free block: merged with free neighbours, then listed. Returns the
 * merged block. */
static block_t *block_release(block_t *block) {
  block_t *next = block_next(block);
  block_t *prev = block_prev(block);
  uint32_t size = block_size(block);

  if (next != NULL && !block_used(next)) {
    bin_remove(next);
    size += block_size(next);
  }
  if (prev != NULL && !block_used(prev)) {
    bin_remove(prev);
    size += block_size(prev);
    block = prev;
  }
  block_set_size(block, size, 0);
  bin_insert(block);
  return block;
}

/* Cut the block down to size (it is in use); the rest becomes free. */
static void block_split(block_t *block, uint32_t size) {
  uint32_t total = block_size(block);
  block_t *rest;

  if (total - size < MIN_BLOCK) {
    return;
  }
  block_set_size(block, size, USED);
  rest = (block_t *)((uintptr_t)block + size);
  rest->prev_size = size;
  rest->size = (total - size) | USED; /* block_release merges and lists it */
  block_release(rest);
}

static int heap_init(void) {
  gemos_memory_t info;

  if (gemos_memory(GEMOS_MEMORY_QUERY, &info) < 0) {
    return 0;
  }
  heap_base = info.base;
  heap_start = info.base + info.size; /* after pages taken without malloc */
  heap_end = heap_start;
  ready = 1;
  return 1;
}

/* Give the system pages back, keeping the free block at the end at least
 * KEEP_AT_END. */
static void heap_trim(block_t *last) {
  uintptr_t new_end;

  if (block_size(last) <= TRIM_ABOVE) {
    return;
  }
  new_end = ((uintptr_t)last + KEEP_AT_END + PAGE - 1U) & ~(uintptr_t)(PAGE - 1U);
  if (gemos_memory((uint32_t)(new_end - heap_base), NULL) < 0) {
    return;
  }
  bin_remove(last);
  heap_end = new_end;
  last->size = (uint32_t)(new_end - (uintptr_t)last);
  last_size = last->size;
  bin_insert(last);
}

/* More pages at the end, for at least bytes more in the last free block.
 * The new space joins that block, or becomes a free block. */
static int heap_grow(uint32_t bytes) {
  uint32_t grow = bytes < GROW_MIN ? GROW_MIN : bytes;
  uint32_t old_size = (uint32_t)(heap_end - heap_base);
  block_t *block;

  grow = (grow + PAGE - 1U) & ~(PAGE - 1U);
  if (grow > LARGEST - old_size) {
    return 0;
  }
  if (gemos_memory(old_size + grow, NULL) < 0) {
    /* without the extra, only what this request needs */
    grow = (bytes + PAGE - 1U) & ~(PAGE - 1U);
    if (gemos_memory(old_size + grow, NULL) < 0) {
      return 0;
    }
  }
  block = (block_t *)heap_end;
  block->prev_size = heap_end != heap_start ? last_size : 0U;
  block->size = grow | USED;
  heap_end += grow;
  last_size = grow;
  block_release(block);
  return 1;
}

static block_t *heap_find(uint32_t size) {
  for (uint32_t bin = bin_of(size); bin < BINS; ++bin) {
    for (block_t *block = bins[bin]; block != NULL; block = block->next_free) {
      if (block_size(block) >= size) {
        return block;
      }
    }
  }
  return NULL;
}

static uint32_t block_for(size_t bytes) {
  uint32_t size;

  if (bytes > LARGEST - HEADER - ALIGN) {
    return 0;
  }
  size = ((uint32_t)bytes + HEADER + ALIGN - 1U) & ~(ALIGN - 1U);
  return size < MIN_BLOCK ? MIN_BLOCK : size;
}

static block_t *block_of(void *pointer) {
  block_t *block = (block_t *)((uintptr_t)pointer - HEADER);
  uint32_t size = block_size(block);
  block_t *next;

  if ((uintptr_t)pointer % ALIGN != 0U || (uintptr_t)block < heap_start ||
      (uintptr_t)block >= heap_end) {
    heap_broken("a pointer malloc did not give out");
  }
  if (!block_used(block) || size < MIN_BLOCK || size % ALIGN != 0U ||
      size > heap_end - (uintptr_t)block) {
    heap_broken("a block freed twice, or written over");
  }
  next = block_next(block);
  if (next != NULL && next->prev_size != size) {
    heap_broken("writes past the end of a block");
  }
  return block;
}

void *malloc(size_t bytes) {
  uint32_t size = block_for(bytes);
  block_t *block;

  if (size == 0U || (!ready && !heap_init())) {
    return NULL;
  }
  block = heap_find(size);
  if (block == NULL) {
    if (!heap_grow(size)) {
      return NULL;
    }
    block = heap_find(size);
    if (block == NULL) {
      return NULL;
    }
  }
  bin_remove(block);
  block->size |= USED;
  block_split(block, size);
  used_bytes += block_size(block);
  return (uint8_t *)block + HEADER;
}

void *calloc(size_t count, size_t size) {
  void *pointer;

  if (size != 0U && count > (size_t)-1 / size) {
    return NULL;
  }
  pointer = malloc(count * size);
  if (pointer != NULL) {
    memset(pointer, 0, count * size);
  }
  return pointer;
}

void free(void *pointer) {
  block_t *block;

  if (pointer == NULL) {
    return;
  }
  block = block_of(pointer);
  used_bytes -= block_size(block);
  block = block_release(block);
  if (block_next(block) == NULL) {
    heap_trim(block);
  }
}

void *realloc(void *pointer, size_t bytes) {
  uint32_t size = block_for(bytes);
  block_t *block;
  block_t *next;
  uint32_t have;
  void *moved;

  if (pointer == NULL) {
    return malloc(bytes);
  }
  if (bytes == 0U) {
    free(pointer);
    return NULL;
  }
  if (size == 0U) {
    return NULL;
  }
  block = block_of(pointer);
  have = block_size(block);
  if (have >= size) {
    used_bytes -= have;
    block_split(block, size);
    used_bytes += block_size(block);
    return pointer;
  }
  next = block_next(block);
  if (next == NULL || (!block_used(next) && block_next(next) == NULL)) {
    /* the last block, or the last but a free one: grow in place */
    uint32_t room = have + (next != NULL ? block_size(next) : 0U);

    if (room < size && heap_grow(size - room)) {
      next = block_next(block); /* the free block after it, now larger */
    }
  }
  if (next != NULL && !block_used(next) && have + block_size(next) >= size) {
    bin_remove(next);
    used_bytes -= have;
    block_set_size(block, have + block_size(next), USED);
    block_split(block, size);
    used_bytes += block_size(block);
    return pointer;
  }
  moved = malloc(bytes);
  if (moved == NULL) {
    return NULL;
  }
  memcpy(moved, pointer, have - HEADER);
  free(pointer);
  return moved;
}

void *aligned_alloc(size_t alignment, size_t bytes) {
  uint8_t *raw;
  block_t *block;
  uintptr_t payload;
  uintptr_t aligned;
  uint32_t lead;

  if (alignment == 0U || (alignment & (alignment - 1U)) != 0U) {
    return NULL;
  }
  if (alignment <= ALIGN) {
    return malloc(bytes);
  }
  if (bytes > LARGEST - 2U * alignment - MIN_BLOCK) {
    return NULL;
  }
  raw = malloc(bytes + alignment + MIN_BLOCK);
  if (raw == NULL) {
    return NULL;
  }
  payload = (uintptr_t)raw;
  if (payload % alignment == 0U) {
    return raw;
  }
  /* room before the aligned payload for a free block */
  aligned = (payload + MIN_BLOCK + alignment - 1U) & ~(uintptr_t)(alignment - 1U);
  block = (block_t *)(payload - HEADER);
  lead = (uint32_t)(aligned - payload);
  {
    uint32_t total = block_size(block);
    block_t *moved = (block_t *)(aligned - HEADER);

    used_bytes -= total;
    moved->prev_size = lead;
    block_set_size(moved, total - lead, USED);
    block->size = lead | USED;
    block_release(block);
    block_split(moved, block_for(bytes));
    used_bytes += block_size(moved);
  }
  return (void *)aligned;
}

size_t malloc_used(void) { return used_bytes; }

size_t malloc_heap_size(void) { return heap_end - heap_start; }
