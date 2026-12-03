/*
 * MEMTEST.ELF (self-test image): the program heap (SYS_memory) and the
 * malloc of userland/common/malloc.c. Exit codes in
 * include/gemos/selftest_abi.h; kernel/selftest.c checks them and that the
 * RAM is all back once the program has ended.
 */

#include "../common/malloc.h"

#include <gemos/selftest_abi.h>
#include <gemos/user_api.h>
#include <stdint.h>
#include <string.h>

#define MB (1024U * 1024U)
#define SMALL_BLOCKS 3000U
#define BIG_BLOCKS 2048U

static uint32_t seed = 12345U;

static uint32_t next_random(void) {
  seed = seed * 1103515245U + 12345U;
  return seed >> 8;
}

static void say_taken(uint32_t mb) {
  char line[40] = "[MEMTEST] Took ";
  char digits[12];
  int at = (int)sizeof(digits);

  digits[--at] = '\0';
  do {
    digits[--at] = (char)('0' + mb % 10U);
    mb /= 10U;
  } while (mb != 0U);
  strcat(line, &digits[at]);
  strcat(line, " MB\n");
  gemos_debug_write(line, strlen(line));
}

static uint8_t pattern(uint32_t block, uint32_t at) {
  return (uint8_t)(block * 31U + at * 7U + (at >> 8));
}

static int test_query(gemos_memory_t *start) {
  if (gemos_memory(GEMOS_MEMORY_QUERY, start) != GEMOS_OK) {
    return 0;
  }
  /* the program is linked at 0x80000000: the heap follows it */
  return start->base > 0x80000000U && start->base % 4096U == 0U &&
         start->size == 0U && start->limit > 512U * MB &&
         start->free_kb > 0U && start->free_kb <= start->total_kb;
}

static int test_direct(const gemos_memory_t *start) {
  gemos_memory_t info;
  volatile uint32_t *heap = (volatile uint32_t *)start->base;

  if (gemos_memory(MB + 1U, &info) != GEMOS_OK || info.size != MB + 4096U ||
      info.free_kb > start->free_kb - 1024U) {
    return 0;
  }
  for (uint32_t i = 0; i < info.size / 4U; ++i) {
    if (heap[i] != 0U) { /* new pages are zeroed */
      return 0;
    }
    heap[i] = i ^ 0x5A5A5A5AU;
  }
  for (uint32_t i = 0; i < info.size / 4U; ++i) {
    if (heap[i] != (i ^ 0x5A5A5A5AU)) {
      return 0;
    }
  }
  if (gemos_memory(4096U, &info) != GEMOS_OK || info.size != 4096U ||
      heap[1] != (1U ^ 0x5A5A5A5AU)) {
    return 0;
  }
  if (gemos_memory(0, &info) != GEMOS_OK || info.size != 0U) {
    return 0;
  }
  /* the page tables stay: a few KB */
  return info.free_kb + 16U >= start->free_kb;
}

static int test_limit(const gemos_memory_t *start) {
  gemos_memory_t info;

  return gemos_memory(start->limit + 1U, &info) == GEMOS_ERR_TOO_BIG &&
         info.size == 0U;
}

static int test_small(void) {
  static uint8_t *blocks[SMALL_BLOCKS];
  static uint16_t sizes[SMALL_BLOCKS];

  for (uint32_t round = 0; round < 3U; ++round) {
    for (uint32_t i = 0; i < SMALL_BLOCKS; ++i) {
      sizes[i] = (uint16_t)(1U + next_random() % 700U);
      blocks[i] = malloc(sizes[i]);
      if (blocks[i] == NULL || (uintptr_t)blocks[i] % 16U != 0U) {
        return 0;
      }
      for (uint32_t at = 0; at < sizes[i]; ++at) {
        blocks[i][at] = pattern(i, at);
      }
    }
    /* free every other one, then the rest in a shuffled order */
    for (uint32_t i = 0; i < SMALL_BLOCKS; i += 2U) {
      for (uint32_t at = 0; at < sizes[i]; ++at) {
        if (blocks[i][at] != pattern(i, at)) {
          return 0;
        }
      }
      free(blocks[i]);
      blocks[i] = NULL;
    }
    for (uint32_t left = SMALL_BLOCKS / 2U; left > 0U; --left) {
      uint32_t i = next_random() % SMALL_BLOCKS;

      while (blocks[i] == NULL) {
        i = (i + 1U) % SMALL_BLOCKS;
      }
      for (uint32_t at = 0; at < sizes[i]; ++at) {
        if (blocks[i][at] != pattern(i, at)) {
          return 0;
        }
      }
      free(blocks[i]);
      blocks[i] = NULL;
    }
    for (uint32_t i = 0; i < SMALL_BLOCKS; ++i) {
      free(blocks[i]);
      blocks[i] = NULL;
    }
    if (malloc_used() != 0U) {
      return 0;
    }
  }
  return 1;
}

static int test_realloc(void) {
  uint8_t *buffer = NULL;
  uint8_t *other = malloc(100);
  uint32_t size = 16U;

  /* a buffer doubling to 8 MB, with a block after it now and then */
  while (size <= 8U * MB) {
    uint32_t old = size / 2U;
    uint8_t *grown = realloc(buffer, size);

    if (grown == NULL) {
      return 0;
    }
    for (uint32_t at = 0; buffer != NULL && at < old; at += 97U) {
      if (grown[at] != pattern(1, at)) {
        return 0;
      }
    }
    for (uint32_t at = buffer != NULL ? old : 0U; at < size; ++at) {
      grown[at] = pattern(1, at);
    }
    buffer = grown;
    if (size == 4096U) {
      free(other);
      other = malloc(5000);
    }
    size *= 2U;
  }
  buffer = realloc(buffer, 1000);
  for (uint32_t at = 0; buffer != NULL && at < 1000U; ++at) {
    if (buffer[at] != pattern(1, at)) {
      return 0;
    }
  }
  free(other);
  if (buffer == NULL) {
    return 0;
  }
  /* realloc to 0 frees; malloc(0) gives a block of its own */
  other = malloc(0);
  if (realloc(buffer, 0) != NULL || other == NULL) {
    return 0;
  }
  free(other);
  return malloc_used() == 0U;
}

static int test_aligned(void) {
  static const uint32_t alignments[] = {16U, 32U, 64U, 4096U, 65536U};
  void *blocks[5];

  for (uint32_t i = 0; i < 5U; ++i) {
    blocks[i] = aligned_alloc(alignments[i], 3000U + i);
    if (blocks[i] == NULL || (uintptr_t)blocks[i] % alignments[i] != 0U) {
      return 0;
    }
    memset(blocks[i], (int)i, 3000U + i);
  }
  for (uint32_t i = 0; i < 5U; ++i) {
    for (uint32_t at = 0; at < 3000U + i; ++at) {
      if (((uint8_t *)blocks[i])[at] != (uint8_t)i) {
        return 0;
      }
    }
    free(blocks[i]);
  }
  return aligned_alloc(24U, 10U) == NULL && malloc_used() == 0U;
}

static int test_calloc(void) {
  uint8_t *dirty = malloc(64U * 1024U);
  uint8_t *clean;

  if (dirty == NULL) {
    return 0;
  }
  memset(dirty, 0xEE, 64U * 1024U);
  free(dirty);
  clean = calloc(1024U, 64U);
  if (clean == NULL) {
    return 0;
  }
  for (uint32_t at = 0; at < 64U * 1024U; ++at) {
    if (clean[at] != 0U) {
      return 0;
    }
  }
  free(clean);
  return calloc(0x10000U, 0x10000U) == NULL && malloc_used() == 0U;
}

/* 1 MB blocks until malloc says no, each checked word by word on a stride */
static int test_all_ram(uint32_t *taken_mb) {
  static uint32_t *blocks[BIG_BLOCKS];
  uint32_t count = 0;
  int ok = 1;

  while (count < BIG_BLOCKS) {
    uint32_t *block = malloc(MB);

    if (block == NULL) {
      break;
    }
    for (uint32_t at = 0; at < MB / 4U; at += 256U) {
      block[at] = count * 0x10001U + at;
    }
    block[MB / 4U - 1U] = ~count;
    blocks[count++] = block;
  }
  *taken_mb = count;
  say_taken(count);
  for (uint32_t i = 0; i < count; ++i) {
    for (uint32_t at = 0; at < MB / 4U; at += 256U) {
      if (blocks[i][at] != i * 0x10001U + at) {
        ok = 0;
      }
    }
    if (blocks[i][MB / 4U - 1U] != ~i) {
      ok = 0;
    }
  }
  /* free in a mixed order: merging must leave one free block */
  for (uint32_t i = 0; i < count; i += 2U) {
    free(blocks[i]);
  }
  for (uint32_t i = 1; i < count; i += 2U) {
    free(blocks[i]);
  }
  return ok && count > 0U && malloc_used() == 0U;
}

static int test_give_back(const gemos_memory_t *start) {
  gemos_memory_t info;

  /* the free block at the end shrinks to 64 KB and a page */
  return gemos_memory(GEMOS_MEMORY_QUERY, &info) == GEMOS_OK &&
         malloc_heap_size() <= 68U * 1024U &&
         info.size <= 68U * 1024U + 4096U &&
         info.free_kb + 2048U >= start->free_kb;
}

int main(int argc, char **argv) {
  gemos_memory_t start;
  uint32_t taken_mb = 0;

  (void)argc;
  (void)argv;
  if (!test_query(&start)) {
    return GEMOS_MEMTEST_QUERY;
  }
  if (!test_direct(&start)) {
    return GEMOS_MEMTEST_DIRECT;
  }
  if (!test_limit(&start)) {
    return GEMOS_MEMTEST_LIMIT;
  }
  if (!test_small()) {
    return GEMOS_MEMTEST_SMALL;
  }
  if (!test_realloc()) {
    return GEMOS_MEMTEST_REALLOC;
  }
  if (!test_aligned()) {
    return GEMOS_MEMTEST_ALIGNED;
  }
  if (!test_calloc()) {
    return GEMOS_MEMTEST_CALLOC;
  }
  if (!test_all_ram(&taken_mb)) {
    return GEMOS_MEMTEST_ALL_RAM;
  }
  if (!test_give_back(&start)) {
    return GEMOS_MEMTEST_GIVE_BACK;
  }
  return GEMOS_MEMTEST_OK;
}
