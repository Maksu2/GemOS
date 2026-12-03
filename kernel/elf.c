#include "elf.h"

#include "process.h"

#include "../drivers/serial.h"
#include "include/irq.h"
#include "memory/paging.h"
#include <string.h>

#define ELF_IDENT_SIZE 16
#define ELF_MAGIC0 0x7FU
#define ELF_MAGIC1 'E'
#define ELF_MAGIC2 'L'
#define ELF_MAGIC3 'F'
#define ELF_CLASS_32 1U
#define ELF_DATA_LSB 1U
#define ELF_TYPE_EXEC 2U
#define ELF_MACHINE_386 3U
#define ELF_VERSION_CURRENT 1U
#define ELF_PHDR_TYPE_LOAD 1U
#define ELF_PHDR_FLAG_WRITE 0x2U
#define ELF_MAX_LOAD_SEGMENTS 2U

typedef struct {
  uint8_t e_ident[ELF_IDENT_SIZE];
  uint16_t e_type;
  uint16_t e_machine;
  uint32_t e_version;
  uint32_t e_entry;
  uint32_t e_phoff;
  uint32_t e_shoff;
  uint32_t e_flags;
  uint16_t e_ehsize;
  uint16_t e_phentsize;
  uint16_t e_phnum;
  uint16_t e_shentsize;
  uint16_t e_shnum;
  uint16_t e_shstrndx;
} __attribute__((packed)) elf32_ehdr_t;

typedef struct {
  uint32_t p_type;
  uint32_t p_offset;
  uint32_t p_vaddr;
  uint32_t p_paddr;
  uint32_t p_filesz;
  uint32_t p_memsz;
  uint32_t p_flags;
  uint32_t p_align;
} __attribute__((packed)) elf32_phdr_t;

typedef struct {
  uintptr_t start;
  uintptr_t end;
} elf_load_region_t;

/* [offset, offset + length) lies inside the image. Written without adding
 * offset and length: the file is untrusted (a copy on GemFS may be damaged
 * or written on another machine) and a 32-bit sum wraps around. */
static int elf_range_in_image(uint32_t offset, uint32_t length,
                              size_t image_size) {
  return offset <= image_size && length <= image_size - offset;
}

static int elf_validate_header(const elf32_ehdr_t *header, size_t image_size) {
  if (header == NULL || image_size < sizeof(*header)) {
    return 0;
  }

  if (header->e_ident[0] != ELF_MAGIC0 || header->e_ident[1] != ELF_MAGIC1 ||
      header->e_ident[2] != ELF_MAGIC2 || header->e_ident[3] != ELF_MAGIC3) {
    return 0;
  }
  if (header->e_ident[4] != ELF_CLASS_32 || header->e_ident[5] != ELF_DATA_LSB) {
    return 0;
  }
  if (header->e_type != ELF_TYPE_EXEC || header->e_machine != ELF_MACHINE_386 ||
      header->e_version != ELF_VERSION_CURRENT) {
    return 0;
  }
  if (header->e_phentsize != sizeof(elf32_phdr_t) || header->e_phnum == 0 ||
      header->e_phnum > ELF_MAX_LOAD_SEGMENTS) {
    return 0;
  }
  if (!elf_range_in_image(header->e_phoff,
                          (uint32_t)header->e_phnum * sizeof(elf32_phdr_t),
                          image_size)) {
    return 0;
  }

  return 1;
}

/* GemOS 0.3 and older put user space at 32-128 MB */
#define ELF_OLD_USER_BASE 0x02000000U
#define ELF_OLD_USER_LIMIT 0x08000000U

static int elf_validate_segment(const elf32_phdr_t *segment, size_t image_size,
                                uintptr_t *lowest_base,
                                uintptr_t *highest_end) {
  /* the heap and a guard page lie between the program and its stack */
  uintptr_t stack_bottom = PAGING_USER_HEAP_LIMIT;
  uintptr_t segment_start;
  uintptr_t segment_end;

  if (segment->p_type != ELF_PHDR_TYPE_LOAD) {
    return 1;
  }
  if (segment->p_memsz < segment->p_filesz) {
    return 0;
  }
  if (!elf_range_in_image(segment->p_offset, segment->p_filesz, image_size)) {
    return 0;
  }
  /* inside user space below the stack, compared without an end that could
   * wrap around */
  if (segment->p_vaddr < PAGING_USER_BASE || segment->p_vaddr >= stack_bottom ||
      segment->p_memsz > stack_bottom - segment->p_vaddr) {
    return 0;
  }

  segment_start = segment->p_vaddr;
  segment_end = segment->p_vaddr + segment->p_memsz;

  if (*lowest_base == 0 || segment_start < *lowest_base) {
    *lowest_base = segment_start;
  }
  if (segment_end > *highest_end) {
    *highest_end = segment_end;
  }

  return 1;
}

/* Segments get their own page protection, so they must not share pages. */
static int elf_regions_overlap(elf_load_region_t a, elf_load_region_t b) {
  uintptr_t a_start = a.start & ~(PAGE_SIZE - 1U);
  uintptr_t b_start = b.start & ~(PAGE_SIZE - 1U);
  uintptr_t a_end = (a.end + PAGE_SIZE - 1U) & ~(PAGE_SIZE - 1U);
  uintptr_t b_end = (b.end + PAGE_SIZE - 1U) & ~(PAGE_SIZE - 1U);

  return a_start < b_end && b_start < a_end;
}

static int elf_entry_in_regions(uintptr_t entry, const elf_load_region_t *regions,
                                size_t region_count) {
  for (size_t i = 0; i < region_count; ++i) {
    if (entry >= regions[i].start && entry < regions[i].end) {
      return 1;
    }
  }

  return 0;
}

/* Map the segment writable for loading; elf_protect_segment() sets the
 * final protection once the contents are in place. */
static int elf_map_segment_pages(process_t *process, const elf32_phdr_t *segment) {
  uintptr_t segment_base = segment->p_vaddr & ~(PAGE_SIZE - 1U);
  uintptr_t segment_end =
      (segment->p_vaddr + segment->p_memsz + PAGE_SIZE - 1U) & ~(PAGE_SIZE - 1U);
  uint32_t flags = PAGE_PRESENT | PAGE_USER | PAGE_WRITABLE;

  for (uintptr_t address = segment_base; address < segment_end;
       address += PAGE_SIZE) {
    uintptr_t frame;

    if (paging_update_page_flags(process->as.page_directory, address, flags)) {
      continue;
    }

    frame = page_frame_alloc();
    if (frame == 0) {
      return 0;
    }
    if (!paging_map_page(process->as.page_directory, address, frame, flags)) {
      page_frame_free(frame);
      return 0;
    }
    ++process->image_pages;
  }

  return 1;
}

/* Segments without PF_W (code, read-only data) become read-only; with
 * CR0.WP the kernel cannot write to them either. */
static void elf_protect_segment(process_t *process,
                                const elf32_phdr_t *segment) {
  uintptr_t segment_base = segment->p_vaddr & ~(PAGE_SIZE - 1U);
  uintptr_t segment_end =
      (segment->p_vaddr + segment->p_memsz + PAGE_SIZE - 1U) & ~(PAGE_SIZE - 1U);

  if (segment->p_flags & ELF_PHDR_FLAG_WRITE) {
    return;
  }
  for (uintptr_t address = segment_base; address < segment_end;
       address += PAGE_SIZE) {
    paging_update_page_flags(process->as.page_directory, address,
                             PAGE_PRESENT | PAGE_USER);
  }
}

int elf_load_into_process(process_t *process, const uint8_t *image,
                          size_t image_size) {
  const elf32_ehdr_t *header = (const elf32_ehdr_t *)image;
  const elf32_phdr_t *segments;
  elf_load_region_t load_regions[ELF_MAX_LOAD_SEGMENTS];
  uintptr_t lowest_base = 0;
  uintptr_t highest_end = 0;
  size_t load_region_count = 0;
  uint32_t interrupt_state;

  if (process == NULL || image == NULL) {
    return 0;
  }
  if (!elf_validate_header(header, image_size)) {
    serial_print("[ELF] Header invalid\n");
    return 0;
  }

  segments = (const elf32_phdr_t *)(image + header->e_phoff);
  for (uint16_t i = 0; i < header->e_phnum; ++i) {
    elf_load_region_t current_region;

    if (!elf_validate_segment(&segments[i], image_size, &lowest_base, &highest_end)) {
      if (segments[i].p_type == ELF_PHDR_TYPE_LOAD &&
          segments[i].p_vaddr >= ELF_OLD_USER_BASE &&
          segments[i].p_vaddr < ELF_OLD_USER_LIMIT) {
        serial_print("[ELF] Built for GemOS 0.3 or older (programs start at "
                     "0x02000000 there): rebuild it\n");
      } else {
        serial_print("[ELF] Segment validation failed\n");
      }
      return 0;
    }
    if (segments[i].p_type != ELF_PHDR_TYPE_LOAD) {
      continue;
    }

    current_region.start = segments[i].p_vaddr;
    current_region.end = segments[i].p_vaddr + segments[i].p_memsz;
    for (size_t j = 0; j < load_region_count; ++j) {
      if (elf_regions_overlap(current_region, load_regions[j])) {
        serial_print("[ELF] Overlapping PT_LOAD rejected\n");
        return 0;
      }
    }
    if (load_region_count >= ELF_MAX_LOAD_SEGMENTS) {
      serial_print("[ELF] Too many PT_LOAD regions\n");
      return 0;
    }
    load_regions[load_region_count++] = current_region;
  }

  if (header->e_entry < lowest_base || header->e_entry >= highest_end ||
      !elf_entry_in_regions(header->e_entry, load_regions, load_region_count)) {
    serial_print("[ELF] Entry out of range\n");
    return 0;
  }

  for (uint16_t i = 0; i < header->e_phnum; ++i) {
    if (segments[i].p_type == ELF_PHDR_TYPE_LOAD &&
        !elf_map_segment_pages(process, &segments[i])) {
      serial_print("[ELF] Failed to map PT_LOAD\n");
      return 0;
    }
  }

  process->user_stack_top = PAGING_USER_STACK_TOP;
  process->user_stack_bottom = PAGING_USER_STACK_BOTTOM;
  for (uintptr_t address = process->user_stack_bottom;
       address < process->user_stack_top; address += PAGE_SIZE) {
    uintptr_t frame = page_frame_alloc();
    if (frame == 0) {
      return 0;
    }
    if (!paging_map_page(process->as.page_directory, address, frame,
                         PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER)) {
      page_frame_free(frame);
      return 0;
    }
  }

  interrupt_state = irq_save();
  page_directory_t *caller_directory = paging_current_directory();
  paging_switch_directory(process->as.page_directory);
  for (uint16_t i = 0; i < header->e_phnum; ++i) {
    const elf32_phdr_t *segment = &segments[i];

    if (segment->p_type != ELF_PHDR_TYPE_LOAD) {
      continue;
    }

    memset((void *)(uintptr_t)segment->p_vaddr, 0, segment->p_memsz);
    memcpy((void *)(uintptr_t)segment->p_vaddr, image + segment->p_offset,
           segment->p_filesz);
  }
  paging_switch_directory(caller_directory);
  irq_restore(interrupt_state);

  for (uint16_t i = 0; i < header->e_phnum; ++i) {
    if (segments[i].p_type == ELF_PHDR_TYPE_LOAD) {
      elf_protect_segment(process, &segments[i]);
    }
  }

  process->entry_eip = header->e_entry;
  process->image_base = lowest_base;
  process->image_end = highest_end;
  process->heap_base = (highest_end + PAGE_SIZE - 1U) & ~(uintptr_t)(PAGE_SIZE - 1U);
  process->heap_size = 0;
  return 1;
}
