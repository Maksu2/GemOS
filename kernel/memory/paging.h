#ifndef PAGING_H
#define PAGING_H

#include <stddef.h>
#include <stdint.h>

#define PAGE_PRESENT 0x1U
#define PAGE_WRITABLE 0x2U
#define PAGE_USER 0x4U
#define PAGE_SIZE 0x1000U
#define PAGE_TABLE_ENTRIES 1024U
#define PAGE_DIRECTORY_ENTRIES 1024U
#define PAGE_FRAME_MASK 0xFFFFF000U

/*
 * Virtual memory, the same in every address space except user space:
 *   0x00000000-0x7FFFFFFF  the kernel's 1:1 map of RAM, as far as there is
 *                          RAM (heap, page frames, page tables, kernel)
 *   0x80000000-0xBFFFFFFF  user space of the current process: the program
 *                          from 0x80000000, its heap after it (SYS_memory),
 *                          the stack below 0xBFFFF000
 *   0xC0000000-0xFFFFFFFF  device memory (framebuffer, registers), mapped
 *                          where there is room, wherever it is physically
 * RAM above 2 GB is not used.
 */
#define PAGING_KERNEL_RAM_LIMIT 0x80000000U
#define PAGING_USER_BASE 0x80000000U
#define PAGING_USER_LIMIT 0xC0000000U
/* one unmapped page above the stack, a guard page below it */
#define PAGING_USER_STACK_TOP 0xBFFFF000U
#define PAGING_USER_STACK_PAGES 16U /* 64 KB */
#define PAGING_USER_STACK_BOTTOM \
  (PAGING_USER_STACK_TOP - PAGING_USER_STACK_PAGES * PAGE_SIZE)
/* the highest address a program's heap may reach: a guard page stays
 * between it and the stack */
#define PAGING_USER_HEAP_LIMIT (PAGING_USER_STACK_BOTTOM - PAGE_SIZE)
#define PAGING_DEVICE_BASE 0xC0000000U
#define PAGING_FRAMEBUFFER_REGION_SIZE (16U * 1024U * 1024U)

typedef struct {
  uint32_t entries[PAGE_TABLE_ENTRIES];
} page_table_t;

typedef struct {
  uint32_t entries[PAGE_DIRECTORY_ENTRIES];
} page_directory_t;

typedef struct {
  page_directory_t *page_directory;
  uintptr_t cr3;
} address_space_t;

/* Build the kernel tables (the 1:1 map of RAM up to frames_end, taken
 * from the first usable pages at frames_start), hand the other usable pages
 * in [frames_start, frames_end) to the frame allocator, map the
 * framebuffer into device memory (vbe_set_framebuffer) and enable
 * paging. */
void paging_init(uintptr_t frames_start, uintptr_t frames_end);
void paging_enable(void);
int paging_self_test(void);

int paging_create_address_space(address_space_t *address_space);
void paging_destroy_address_space(address_space_t *address_space);
int paging_map_page(page_directory_t *directory, uintptr_t virtual_address,
                    uintptr_t physical_address, uint32_t flags);
/* Remove a page of user space from the directory; its frame, 0 if none. */
uintptr_t paging_unmap_page(page_directory_t *directory,
                            uintptr_t virtual_address);
int paging_update_page_flags(page_directory_t *directory, uintptr_t virtual_address,
                             uint32_t flags);
void paging_switch_directory(page_directory_t *directory);
page_directory_t *paging_current_directory(void);
int paging_is_user_range_mapped(page_directory_t *directory, uintptr_t address,
                                size_t length, int writable);

/* Remove a page from the kernel's identity map in every address space (they
 * share the kernel page tables); used for guard pages. */
void paging_unmap_kernel_page(uintptr_t address);

/* Map device registers, uncached, into device memory (whole 4 MB page
 * tables) and return their virtual address, NULL when device memory is
 * full. Only before process_init: every process's page directory is a
 * copy of the kernel's. */
volatile void *paging_map_mmio(uintptr_t physical, uint32_t size);

/* Pages of RAM the frame allocator has (free or not) and free now. */
uint32_t page_frames_total(void);
uint32_t page_frames_free(void);

uintptr_t page_frame_alloc(void);
void page_frame_free(uintptr_t frame);

page_directory_t *paging_get_directory(void);

#endif /* PAGING_H */
