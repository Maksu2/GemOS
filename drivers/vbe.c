/*
 * GemOS VBE / BGA Driver
 *
 * Provides access to the linear framebuffer for graphics output.
 * Supports BGA (Bochs Graphics Adapter) page flipping for tear-free rendering.
 *
 * BGA registers are accessed via I/O ports 0x01CE (index) / 0x01CF (data).
 * Page flipping works by changing the Y_OFFSET register to point to
 * a different page in VRAM. This is instantaneous and atomic.
 */

#include "vbe.h"
#include <io.h>
#include <string.h>

/* Framebuffer state */
static uint32_t *fb_addr = 0;
static uint16_t fb_width = 0;
static uint16_t fb_height = 0;
static uint8_t fb_bpp = 0;
static uint16_t fb_pitch = 0;

/* BGA Page Flipping */
#define BGA_INDEX_PORT 0x01CE
#define BGA_DATA_PORT 0x01CF
#define BGA_REG_ID 0x0000
#define BGA_REG_XRES 0x0001
#define BGA_REG_YRES 0x0002
#define BGA_REG_BPP 0x0003
#define BGA_REG_Y_OFFSET 0x0009
#define BGA_REG_VIDEO_MEMORY_64K 0x000A
#define BGA_ID_FIRST 0xB0C0 /* VBE_DISPI_ID0 .. ID5 */
#define BGA_ID_LAST 0xB0C5

static uint32_t page_size = 0;   /* Bytes per page */
static int current_page = 0;     /* Currently displayed page (0 or 1) */
static int bga_flip_enabled = 0; /* Whether page flipping is available */

/* BGA register access */
static void bga_write(uint16_t reg, uint16_t val) {
  outw(BGA_INDEX_PORT, reg);
  outw(BGA_DATA_PORT, val);
}

static uint16_t bga_read(uint16_t reg) {
  outw(BGA_INDEX_PORT, reg);
  return inw(BGA_DATA_PORT);
}

/* A Bochs/QEMU display adapter that drives the mode the BIOS set. On other
 * cards the ports read back 0xFFFF (or anything else). */
static int bga_present(void) {
  uint16_t id = bga_read(BGA_REG_ID);

  return id >= BGA_ID_FIRST && id <= BGA_ID_LAST &&
         bga_read(BGA_REG_XRES) == fb_width &&
         bga_read(BGA_REG_YRES) == fb_height &&
         bga_read(BGA_REG_BPP) == fb_bpp;
}

/* Initialize VBE driver */
void vbe_init(uint32_t framebuffer_addr, uint16_t width, uint16_t height,
              uint8_t bpp, uint16_t pitch) {
  fb_addr = (uint32_t *)(uintptr_t)framebuffer_addr;
  fb_width = width;
  fb_height = height;
  fb_bpp = bpp;
  fb_pitch = pitch;

  page_size = (uint32_t)pitch * height;

  /* Page flipping needs a BGA and VRAM for two pages; otherwise the kernel
   * copies each frame to the visible framebuffer. */
  bga_flip_enabled = 0;
  current_page = 0;
  if (bga_present()) {
    uint32_t vram_total =
        (uint32_t)bga_read(BGA_REG_VIDEO_MEMORY_64K) * 65536U;

    bga_flip_enabled = vram_total >= page_size * 2U;
  }
}

/* Get pointer to the back page (the one we render to) */
uint32_t *vbe_get_back_page(void) {
  if (!bga_flip_enabled)
    return fb_addr;

  /* Back page is the opposite of current_page */
  int back = 1 - current_page;
  return (uint32_t *)((uint8_t *)fb_addr + back * page_size);
}

/* The page on the screen now (the framebuffer without page flipping) */
uint32_t *vbe_get_front_page(void) {
  if (!bga_flip_enabled)
    return fb_addr;
  return (uint32_t *)((uint8_t *)fb_addr + current_page * page_size);
}

/* Flip: make the back page visible, swap roles */
void vbe_flip(void) {
  if (!bga_flip_enabled)
    return;

  /* The back page (which we just rendered to) becomes the front */
  int back = 1 - current_page;
  bga_write(BGA_REG_Y_OFFSET, (uint16_t)(back * fb_height));
  current_page = back;
}

int vbe_has_page_flip(void) { return bga_flip_enabled; }

/* Getters */
void vbe_put_rect(void *page, const uint32_t *src, uint32_t src_pitch, int x,
                  int y, int w, int h) {
  uint8_t *dst_row = (uint8_t *)page + (uint32_t)y * fb_pitch;
  const uint8_t *src_row =
      (const uint8_t *)src + (uint32_t)y * src_pitch + (uint32_t)x * 4U;

  if (w <= 0 || h <= 0) {
    return;
  }
  for (int row = 0; row < h; ++row) {
    const uint32_t *in = (const uint32_t *)src_row;

    if (fb_bpp == 32) {
      memcpy(dst_row + (uint32_t)x * 4U, in, (size_t)w * 4U);
    } else if (fb_bpp == 24) {
      uint8_t *out = dst_row + (uint32_t)x * 3U;
      for (int i = 0; i < w; ++i, out += 3) {
        uint32_t p = in[i];
        out[0] = (uint8_t)p;         /* blue */
        out[1] = (uint8_t)(p >> 8);  /* green */
        out[2] = (uint8_t)(p >> 16); /* red */
      }
    } else if (fb_bpp == 16) {
      uint16_t *out = (uint16_t *)(dst_row + (uint32_t)x * 2U);
      for (int i = 0; i < w; ++i) {
        uint32_t p = in[i];
        out[i] = (uint16_t)(((p >> 8) & 0xF800U) | ((p >> 5) & 0x07E0U) |
                            ((p >> 3) & 0x001FU));
      }
    }
    dst_row += fb_pitch;
    src_row += src_pitch;
  }
}

void vbe_put_screen(void *page, const uint32_t *src, uint32_t src_pitch) {
  if (fb_bpp == 32 && src_pitch == fb_pitch) {
    memcpy(page, src, (size_t)fb_pitch * fb_height);
  } else {
    vbe_put_rect(page, src, src_pitch, 0, 0, fb_width, fb_height);
  }
}

uint16_t vbe_get_width(void) { return fb_width; }
uint16_t vbe_get_height(void) { return fb_height; }
uint8_t vbe_get_bpp(void) { return fb_bpp; }
uint16_t vbe_get_pitch(void) { return fb_pitch; }
uint32_t *vbe_get_framebuffer(void) { return fb_addr; }

void vbe_set_framebuffer(void *virtual_address) {
  fb_addr = (uint32_t *)virtual_address;
}
