#include "paging.h"
#include "../../drivers/serial.h"
#include "../../drivers/vbe.h"
#include "pmm.h"
#include <string.h>

#define PAGE_DIRECTORY_INDEX(addr) (((addr) >> 22) & 0x3FFU)
#define PAGE_TABLE_INDEX(addr) (((addr) >> 12) & 0x3FFU)
#define PAGE_ALIGN_DOWN(value) ((value) & ~(PAGE_SIZE - 1U))
#define PAGE_ALIGN_UP(value) (((value) + PAGE_SIZE - 1U) & ~(PAGE_SIZE - 1U))
#define TABLE_SPAN 0x400000U /* one page table maps 4 MB */
#define PAGE_WRITE_THROUGH 0x08U
#define PAGE_CACHE_DISABLE 0x10U
/* frame bitmap: one bit a page of the kernel's 2 GB of RAM (64 KB) */
#define FRAME_BITMAP_WORDS (PAGING_KERNEL_RAM_LIMIT / PAGE_SIZE / 32U)

static page_directory_t kernel_page_directory
    __attribute__((aligned(PAGE_SIZE)));
static int paging_initialized = 0;
/* the 1:1 map of RAM ends here (a multiple of 4 MB) */
static uintptr_t identity_end = 0;
/* device memory is handed out from here, 4 MB at a time */
static uintptr_t device_next = PAGING_DEVICE_BASE;
/* Page frames: bit set = in use (or not RAM). The bitmap itself lies in
 * the first usable pages of the pool, so a small machine does not pay for
 * the 2 GB a big one may have. */
static uintptr_t frame_pool_start = 0;
static uintptr_t frame_pool_end = 0;
static uint32_t *frame_bitmap = NULL;
static uint32_t frame_words = 0;
static uint32_t frame_hint = 0; /* no free page in words below it */
static uint32_t frame_total = 0;
static uint32_t frame_free_count = 0;
static page_directory_t *current_page_directory = &kernel_page_directory;

static uintptr_t paging_frame_pool_page_count(void) {
  if (frame_pool_end <= frame_pool_start) {
    return 0;
  }
  return (frame_pool_end - frame_pool_start) / PAGE_SIZE;
}

static uintptr_t paging_read_cr3(void) {
  uintptr_t cr3;
  __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
  return cr3;
}

static void paging_flush_tlb(uintptr_t address) {
  __asm__ volatile("invlpg (%0)" : : "r"(address) : "memory");
}

static void paging_halt(const char *message) {
  serial_print(message);
  for (;;) {
    __asm__ volatile("cli; hlt");
  }
}

static int frame_used(uint32_t index) {
  return (frame_bitmap[index / 32U] >> (index % 32U)) & 1U;
}

static void frame_mark(uint32_t index, int used) {
  if (used) {
    frame_bitmap[index / 32U] |= 1U << (index % 32U);
  } else {
    frame_bitmap[index / 32U] &= ~(1U << (index % 32U));
  }
}

/* Paging is still off: the pool's pages are reached by their physical
 * addresses. The first usable pages hold the bitmap; holes in the E820
 * map (firmware tables, missing RAM) are never handed out. */
static void paging_init_frame_pool(uintptr_t start, uintptr_t end) {
  uintptr_t pages;
  uintptr_t bitmap_pages;
  uintptr_t run = 0;
  uintptr_t bitmap_at = 0;

  frame_pool_start = PAGE_ALIGN_UP(start);
  frame_pool_end = end > PAGING_KERNEL_RAM_LIMIT ? PAGING_KERNEL_RAM_LIMIT
                                                 : PAGE_ALIGN_DOWN(end);
  if (frame_pool_start >= frame_pool_end) {
    paging_halt("[PAGING] Frame pool unavailable\n");
  }
  pages = paging_frame_pool_page_count();
  frame_words = (uint32_t)((pages + 31U) / 32U);
  bitmap_pages = PAGE_ALIGN_UP(frame_words * 4U) / PAGE_SIZE;

  /* the bitmap needs contiguous pages */
  for (uintptr_t i = 0; i < pages && bitmap_at == 0; ++i) {
    uintptr_t page = frame_pool_start + i * PAGE_SIZE;

    run = pmm_page_usable(page) ? run + 1U : 0U;
    if (run == bitmap_pages) {
      bitmap_at = page - (bitmap_pages - 1U) * PAGE_SIZE;
    }
  }
  if (bitmap_at == 0) {
    paging_halt("[PAGING] No room for the frame bitmap\n");
  }
  frame_bitmap = (uint32_t *)bitmap_at;
  memset(frame_bitmap, 0xFF, bitmap_pages * PAGE_SIZE);
  frame_total = 0;
  for (uint32_t i = 0; i < (uint32_t)pages; ++i) {
    uintptr_t page = frame_pool_start + (uintptr_t)i * PAGE_SIZE;

    if (page >= bitmap_at && page < bitmap_at + bitmap_pages * PAGE_SIZE) {
      continue;
    }
    if (pmm_page_usable(page)) {
      frame_mark(i, 0);
      frame_total++;
    }
  }
  frame_hint = 0;
  frame_free_count = frame_total;

  serial_print("[PAGING] Frame pool: 0x");
  serial_print_hex((uint32_t)frame_pool_start);
  serial_print(" - 0x");
  serial_print_hex((uint32_t)frame_pool_end);
  serial_print(" pages=");
  serial_print_dec(frame_total);
  serial_print("\n");
}

static page_table_t *paging_get_table(page_directory_t *directory,
                                      uint32_t directory_index) {
  uint32_t entry = directory->entries[directory_index];

  if ((entry & PAGE_PRESENT) == 0) {
    return NULL;
  }
  return (page_table_t *)(uintptr_t)(entry & PAGE_FRAME_MASK);
}

static page_table_t *paging_get_or_create_table(page_directory_t *directory,
                                                uint32_t directory_index,
                                                uint32_t flags) {
  page_table_t *table = paging_get_table(directory, directory_index);
  uintptr_t table_frame;
  uint32_t directory_flags = PAGE_PRESENT | PAGE_WRITABLE;

  if (table != NULL) {
    if (flags & PAGE_USER) {
      directory->entries[directory_index] |= PAGE_USER;
    }
    return table;
  }

  table_frame = page_frame_alloc();
  if (table_frame == 0) {
    return NULL;
  }

  table = (page_table_t *)(uintptr_t)table_frame;
  memset(table, 0, sizeof(*table));
  if (flags & PAGE_USER) {
    directory_flags |= PAGE_USER;
  }

  directory->entries[directory_index] =
      ((uint32_t)table_frame & PAGE_FRAME_MASK) | directory_flags;

  return table;
}

/* A kernel page table from the frame pool, mapping 4 MB from physical
 * (a multiple of 4 MB) at directory_index. 0 when the pool is empty. */
static int paging_install_kernel_table(uint32_t directory_index,
                                       uintptr_t physical, uint32_t flags) {
  uintptr_t frame = page_frame_alloc();
  page_table_t *table = (page_table_t *)frame;

  if (frame == 0) {
    return 0;
  }
  for (uint32_t i = 0; i < PAGE_TABLE_ENTRIES; ++i) {
    table->entries[i] =
        ((uint32_t)(physical + (uintptr_t)i * PAGE_SIZE) & PAGE_FRAME_MASK) |
        PAGE_PRESENT | PAGE_WRITABLE | flags;
  }
  kernel_page_directory.entries[directory_index] =
      ((uint32_t)frame & PAGE_FRAME_MASK) | PAGE_PRESENT | PAGE_WRITABLE;
  return 1;
}

/* The 1:1 map of RAM up to end (rounded up to 4 MB, at most 2 GB). */
static void paging_build_identity_map(uintptr_t end) {
  identity_end = end > PAGING_KERNEL_RAM_LIMIT - TABLE_SPAN
                     ? PAGING_KERNEL_RAM_LIMIT
                     : (end + TABLE_SPAN - 1U) & ~(uintptr_t)(TABLE_SPAN - 1U);
  for (uintptr_t region = 0; region < identity_end; region += TABLE_SPAN) {
    if (!paging_install_kernel_table(PAGE_DIRECTORY_INDEX((uint32_t)region),
                                     region, 0)) {
      paging_halt("[PAGING] No page frames for the kernel's map of RAM\n");
    }
  }
}

/* Map [physical, physical + size) into device memory, whole tables from
 * the 4 MB line below physical. */
static void *paging_map_device(uintptr_t physical, uint32_t size,
                               uint32_t flags) {
  uintptr_t first = physical & ~(uintptr_t)(TABLE_SPAN - 1U);
  uint64_t last = (uint64_t)physical + size;
  uintptr_t tables;
  uintptr_t virtual_base = device_next;

  if (size == 0U) {
    return NULL;
  }
  if (last > 0x100000000ULL) {
    last = 0x100000000ULL; /* a card in the last megabytes below 4 GB */
  }
  tables = (uintptr_t)((last - first + TABLE_SPAN - 1U) / TABLE_SPAN);
  if ((uint64_t)device_next + (uint64_t)tables * TABLE_SPAN > 0x100000000ULL) {
    serial_print("[PAGING] Device memory is full\n");
    return NULL;
  }
  for (uintptr_t i = 0; i < tables; ++i) {
    if (!paging_install_kernel_table(
            PAGE_DIRECTORY_INDEX((uint32_t)(virtual_base + i * TABLE_SPAN)),
            first + i * TABLE_SPAN, flags)) {
      serial_print("[PAGING] No page frames for device memory\n");
      return NULL;
    }
  }
  device_next = virtual_base + tables * TABLE_SPAN;
  return (void *)(virtual_base + (physical - first));
}

volatile void *paging_map_mmio(uintptr_t physical, uint32_t size) {
  /* uncached: reads and writes reach the device as they are */
  return paging_map_device(physical, size,
                           PAGE_WRITE_THROUGH | PAGE_CACHE_DISABLE);
}

void paging_unmap_kernel_page(uintptr_t address) {
  page_table_t *table =
      paging_get_table(&kernel_page_directory, PAGE_DIRECTORY_INDEX(address));

  if (table == NULL) {
    return;
  }
  table->entries[PAGE_TABLE_INDEX(address)] &= ~PAGE_PRESENT;
  paging_flush_tlb(PAGE_ALIGN_DOWN(address));
}

uintptr_t page_frame_alloc(void) {
  for (uint32_t pass = 0; pass < 2U; ++pass) {
    uint32_t from = pass == 0U ? frame_hint : 0U;
    uint32_t to = pass == 0U ? frame_words : frame_hint;

    for (uint32_t word = from; word < to; ++word) {
      uint32_t bits = frame_bitmap[word];

      if (bits == 0xFFFFFFFFU) {
        continue;
      }
      for (uint32_t bit = 0; bit < 32U; ++bit) {
        uint32_t index = word * 32U + bit;
        uintptr_t frame;

        if ((bits >> bit) & 1U) {
          continue;
        }
        frame_mark(index, 1);
        frame_free_count--;
        frame_hint = word;
        frame = frame_pool_start + (uintptr_t)index * PAGE_SIZE;
        memset((void *)frame, 0, PAGE_SIZE);
        return frame;
      }
    }
  }

  serial_print("[PAGING] Frame allocation failed\n");
  return 0;
}

uint32_t page_frames_total(void) { return frame_total; }

uint32_t page_frames_free(void) { return frame_free_count; }

void page_frame_free(uintptr_t frame) {
  uint32_t index;

  if (frame < frame_pool_start || frame >= frame_pool_end) {
    return;
  }

  index = (uint32_t)((PAGE_ALIGN_DOWN(frame) - frame_pool_start) / PAGE_SIZE);
  if (!frame_used(index)) {
    serial_print("[PAGING] Freed a free page frame 0x");
    serial_print_hex((uint32_t)frame);
    serial_print("\n");
    return;
  }
  frame_mark(index, 0);
  frame_free_count++;
  if (index / 32U < frame_hint) {
    frame_hint = index / 32U;
  }
}

void paging_enable(void) {
  uintptr_t directory_address = (uintptr_t)&kernel_page_directory;
  uint32_t cr0;

  __asm__ volatile("mov %0, %%cr3" : : "r"(directory_address) : "memory");
  __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
  /* PG, and WP: read-only pages are read-only for the kernel too */
  cr0 |= 0x80000000U | 0x00010000U;
  __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
  __asm__ volatile("jmp 1f\n1:" : : : "memory");
}

void paging_init(uintptr_t frames_start, uintptr_t frames_end) {
  if (paging_initialized) {
    return;
  }

  paging_initialized = 1;

  serial_print("[PAGING] Initializing...\n");

  memset(&kernel_page_directory, 0, sizeof(kernel_page_directory));
  paging_init_frame_pool(frames_start, frames_end);
  paging_build_identity_map(frame_pool_end);
  serial_print("[PAGING] Kernel map of RAM: 0-0x");
  serial_print_hex((uint32_t)identity_end);
  serial_print("\n");

  /* From here to paging_enable nothing may print: the boot console
   * already draws at the framebuffer's virtual address. */
  if (vbe_get_framebuffer() != NULL) {
    void *framebuffer = paging_map_device(
        (uintptr_t)vbe_get_framebuffer(), PAGING_FRAMEBUFFER_REGION_SIZE, 0);

    if (framebuffer == NULL) {
      paging_halt("[PAGING] No room for the framebuffer\n");
    }
    vbe_set_framebuffer(framebuffer);
  }
  paging_enable();
  current_page_directory = &kernel_page_directory;

  serial_print("[PAGING] Page directory: 0x");
  serial_print_hex((uint32_t)(uintptr_t)&kernel_page_directory);
  serial_print("\n");
  serial_print("[PAGING] Device memory used: 0x");
  serial_print_hex((uint32_t)PAGING_DEVICE_BASE);
  serial_print("-0x");
  serial_print_hex((uint32_t)device_next);
  serial_print("\n");
  serial_print("[PAGING] Enabled successfully\n");
}

int paging_self_test(void) {
  address_space_t scratch;
  uintptr_t old_cr3 = paging_read_cr3();

  if (!paging_create_address_space(&scratch)) {
    serial_print("[PAGING] Self-test create failed\n");
    return 0;
  }

  paging_switch_directory(scratch.page_directory);
  serial_print("[PAGING] Self-test switch old=0x");
  serial_print_hex((uint32_t)old_cr3);
  serial_print(" new=0x");
  serial_print_hex((uint32_t)scratch.cr3);
  serial_print("\n");
  paging_switch_directory(&kernel_page_directory);
  paging_destroy_address_space(&scratch);
  return 1;
}

int paging_create_address_space(address_space_t *address_space) {
  uintptr_t directory_frame;

  if (address_space == NULL) {
    return 0;
  }

  directory_frame = page_frame_alloc();
  if (directory_frame == 0) {
    return 0;
  }

  address_space->page_directory = (page_directory_t *)(uintptr_t)directory_frame;
  memset(address_space->page_directory, 0, sizeof(page_directory_t));
  memcpy(address_space->page_directory->entries, kernel_page_directory.entries,
         sizeof(kernel_page_directory.entries));
  address_space->cr3 = directory_frame;
  return 1;
}

void paging_destroy_address_space(address_space_t *address_space) {
  page_directory_t *directory;

  if (address_space == NULL || address_space->page_directory == NULL ||
      address_space->page_directory == &kernel_page_directory) {
    return;
  }

  directory = address_space->page_directory;
  for (uint32_t directory_index = PAGE_DIRECTORY_INDEX(PAGING_USER_BASE);
       directory_index < PAGE_DIRECTORY_INDEX(PAGING_USER_LIMIT - 1U) + 1U;
       ++directory_index) {
    page_table_t *table = paging_get_table(directory, directory_index);

    if (table == NULL) {
      continue;
    }

    for (uint32_t table_index = 0; table_index < PAGE_TABLE_ENTRIES;
         ++table_index) {
      uint32_t entry = table->entries[table_index];
      if (entry & PAGE_PRESENT) {
        page_frame_free((uintptr_t)(entry & PAGE_FRAME_MASK));
      }
    }

    page_frame_free((uintptr_t)table);
    directory->entries[directory_index] = 0;
  }

  page_frame_free((uintptr_t)directory);
  address_space->page_directory = NULL;
  address_space->cr3 = 0;
}

int paging_map_page(page_directory_t *directory, uintptr_t virtual_address,
                    uintptr_t physical_address, uint32_t flags) {
  uint32_t directory_index;
  uint32_t table_index;
  page_table_t *table;

  if (directory == NULL) {
    return 0;
  }

  virtual_address = PAGE_ALIGN_DOWN(virtual_address);
  physical_address = PAGE_ALIGN_DOWN(physical_address);
  directory_index = PAGE_DIRECTORY_INDEX((uint32_t)virtual_address);
  table_index = PAGE_TABLE_INDEX((uint32_t)virtual_address);
  table = paging_get_or_create_table(directory, directory_index, flags);
  if (table == NULL) {
    return 0;
  }
  if (table->entries[table_index] & PAGE_PRESENT) {
    return 0;
  }

  table->entries[table_index] =
      ((uint32_t)physical_address & PAGE_FRAME_MASK) | PAGE_PRESENT |
      (flags & (PAGE_WRITABLE | PAGE_USER));
  if (directory == current_page_directory) {
    paging_flush_tlb(virtual_address);
  }
  return 1;
}

uintptr_t paging_unmap_page(page_directory_t *directory,
                            uintptr_t virtual_address) {
  page_table_t *table;
  uint32_t entry;

  if (directory == NULL || virtual_address < PAGING_USER_BASE ||
      virtual_address >= PAGING_USER_LIMIT) {
    return 0;
  }
  virtual_address = PAGE_ALIGN_DOWN(virtual_address);
  table = paging_get_table(directory,
                           PAGE_DIRECTORY_INDEX((uint32_t)virtual_address));
  if (table == NULL) {
    return 0;
  }
  entry = table->entries[PAGE_TABLE_INDEX((uint32_t)virtual_address)];
  if ((entry & PAGE_PRESENT) == 0) {
    return 0;
  }
  table->entries[PAGE_TABLE_INDEX((uint32_t)virtual_address)] = 0;
  if (directory == current_page_directory) {
    paging_flush_tlb(virtual_address);
  }
  return entry & PAGE_FRAME_MASK;
}

int paging_update_page_flags(page_directory_t *directory, uintptr_t virtual_address,
                             uint32_t flags) {
  uint32_t directory_index;
  uint32_t table_index;
  page_table_t *table;
  uint32_t entry_flags;

  if (directory == NULL) {
    return 0;
  }

  virtual_address = PAGE_ALIGN_DOWN(virtual_address);
  directory_index = PAGE_DIRECTORY_INDEX((uint32_t)virtual_address);
  table_index = PAGE_TABLE_INDEX((uint32_t)virtual_address);
  table = paging_get_table(directory, directory_index);
  if (table == NULL || (table->entries[table_index] & PAGE_PRESENT) == 0) {
    return 0;
  }

  entry_flags = PAGE_PRESENT | (flags & (PAGE_WRITABLE | PAGE_USER));
  table->entries[table_index] =
      (table->entries[table_index] & PAGE_FRAME_MASK) | entry_flags;
  if (flags & PAGE_USER) {
    directory->entries[directory_index] |= PAGE_USER;
  }
  if (directory == current_page_directory) {
    paging_flush_tlb(virtual_address);
  }
  return 1;
}

void paging_switch_directory(page_directory_t *directory) {
  uintptr_t directory_address;

  if (directory == NULL || directory == current_page_directory) {
    return;
  }

  directory_address = (uintptr_t)directory;
  __asm__ volatile("mov %0, %%cr3" : : "r"(directory_address) : "memory");
  current_page_directory = directory;
}

page_directory_t *paging_current_directory(void) {
  return current_page_directory;
}

int paging_is_user_range_mapped(page_directory_t *directory, uintptr_t address,
                                size_t length, int writable) {
  uintptr_t end;
  uintptr_t page;

  if (directory == NULL) {
    return 0;
  }

  if (length == 0) {
    return 1;
  }

  if (address < PAGING_USER_BASE || address >= PAGING_USER_LIMIT) {
    return 0;
  }

  if (address + length < address) {
    return 0;
  }

  end = address + length - 1U;
  if (end >= PAGING_USER_LIMIT) {
    return 0;
  }

  for (page = PAGE_ALIGN_DOWN(address); page <= PAGE_ALIGN_DOWN(end);
       page += PAGE_SIZE) {
    uint32_t directory_index = PAGE_DIRECTORY_INDEX((uint32_t)page);
    uint32_t table_index = PAGE_TABLE_INDEX((uint32_t)page);
    uint32_t directory_entry = directory->entries[directory_index];
    page_table_t *table;
    uint32_t page_entry;

    if ((directory_entry & (PAGE_PRESENT | PAGE_USER)) !=
        (PAGE_PRESENT | PAGE_USER)) {
      return 0;
    }

    table = (page_table_t *)(uintptr_t)(directory_entry & PAGE_FRAME_MASK);
    page_entry = table->entries[table_index];
    if ((page_entry & (PAGE_PRESENT | PAGE_USER)) !=
        (PAGE_PRESENT | PAGE_USER)) {
      return 0;
    }
    if (writable && (page_entry & PAGE_WRITABLE) == 0) {
      return 0;
    }
  }

  return 1;
}

page_directory_t *paging_get_directory(void) { return &kernel_page_directory; }
