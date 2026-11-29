/*
 * Text console on the framebuffer (kernel/ui/textcon.h). The text is kept
 * in a small character grid; scrolling draws the grid again, so the
 * framebuffer is only ever written (reading video memory is slow on real
 * cards).
 */

#include "textcon.h"

#include "../../drivers/serial.h"
#include "../../drivers/vbe.h"
#include "../include/boot_info.h"
#include <stddef.h>
#include <stdint.h>

#define MAX_COLS 160
#define MAX_ROWS 70
#define BOOT_INK 0xC8C6BFU
#define BOOT_PAPER 0x000000U
#define PANIC_INK 0xFFFFFFU
#define PANIC_PAPER 0x8B2E1FU /* the rust of the theme, darker */

static char grid[MAX_ROWS][MAX_COLS];
static const uint8_t *font;    /* 256 glyphs of 16 bytes */
static uint8_t *screen;        /* the boot framebuffer */
static uint32_t pitch;
static uint32_t bpp;
static int width;
static int height;
static int scale;
static int cols;
static int rows;
static int row;
static int col;
static int active;
static int panic;
static uint32_t ink;
static uint32_t paper;
static char line_start[8];  /* the start of the current line, while stopped */
static int line_length;

static void put_pixel(uint8_t *base, int x, int y, uint32_t rgb) {
  uint8_t *at = base + (uint32_t)y * pitch;

  if (bpp == 32U) {
    ((uint32_t *)at)[x] = rgb;
  } else if (bpp == 24U) {
    at += (uint32_t)x * 3U;
    at[0] = (uint8_t)rgb;
    at[1] = (uint8_t)(rgb >> 8);
    at[2] = (uint8_t)(rgb >> 16);
  } else {
    ((uint16_t *)at)[x] = (uint16_t)(((rgb >> 8) & 0xF800U) |
                                     ((rgb >> 5) & 0x07E0U) |
                                     ((rgb >> 3) & 0x001FU));
  }
}

/* The page on the screen: with BGA page flipping (QEMU) the desktop may
 * show page 1 */
static uint8_t *page(void) {
  return vbe_get_framebuffer() != NULL ? (uint8_t *)vbe_get_front_page()
                                       : screen;
}

static void draw_cell(uint8_t *base, int r, int c) {
  const uint8_t *glyph = font + (uint8_t)grid[r][c] * 16U;
  int x0 = c * 8 * scale;
  int y0 = r * 16 * scale;

  for (int gy = 0; gy < 16 * scale; ++gy) {
    uint8_t bits = glyph[gy / scale];
    for (int gx = 0; gx < 8 * scale; ++gx) {
      put_pixel(base, x0 + gx, y0 + gy,
                (bits & (0x80U >> (gx / scale))) ? ink : paper);
    }
  }
}

static void clear(void) {
  uint8_t *base = page();

  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      put_pixel(base, x, y, paper);
    }
  }
  for (int r = 0; r < MAX_ROWS; ++r) {
    for (int c = 0; c < MAX_COLS; ++c) {
      grid[r][c] = ' ';
    }
  }
  row = 0;
  col = 0;
}

static void scroll(void) {
  uint8_t *base = page();

  for (int r = 1; r < rows; ++r) {
    for (int c = 0; c < cols; ++c) {
      grid[r - 1][c] = grid[r][c];
    }
  }
  for (int c = 0; c < cols; ++c) {
    grid[rows - 1][c] = ' ';
  }
  for (int r = 0; r < rows; ++r) {
    for (int c = 0; c < cols; ++c) {
      draw_cell(base, r, c);
    }
  }
  row = rows - 1;
}

static void put(char c) {
  if (c == '\r') {
    return;
  }
  if (c == '\n' || col >= cols) {
    col = 0;
    if (++row >= rows) {
      scroll();
    }
    if (c == '\n') {
      return;
    }
  }
  grid[row][col] = (c >= 0x20 && c < 0x7F) ? c : '?';
  draw_cell(page(), row, col);
  ++col;
}

void textcon_init(void) {
  const uint8_t *info = boot_info.vbe_mode_info;

  font = (const uint8_t *)(uintptr_t)boot_info.font_8x16;
  screen = (uint8_t *)(uintptr_t)(info[40] | (info[41] << 8) |
                                  (info[42] << 16) | ((uint32_t)info[43] << 24));
  pitch = (uint32_t)(info[16] | (info[17] << 8));
  width = info[18] | (info[19] << 8);
  height = info[20] | (info[21] << 8);
  bpp = info[25];
  if (font == NULL || screen == NULL || width <= 0 || height <= 0 ||
      (bpp != 16U && bpp != 24U && bpp != 32U)) {
    return; /* no font from the BIOS, or a screen it cannot draw on */
  }
  scale = width >= 1600 ? 2 : 1;
  cols = width / (8 * scale);
  rows = height / (16 * scale);
  cols = cols > MAX_COLS ? MAX_COLS : cols;
  rows = rows > MAX_ROWS ? MAX_ROWS : rows;
  ink = BOOT_INK;
  paper = BOOT_PAPER;
  clear();
  active = 1;
  serial_set_mirror(textcon_putc);
}

void textcon_stop(void) { active = 0; }

/* A line that starts with [PANIC]: a red screen from here on */
static int panic_line(void) {
  static const char tag[] = "[PANIC]";

  for (int i = 0; i < 7; ++i) {
    if (line_start[i] != tag[i]) {
      return 0;
    }
  }
  return 1;
}

void textcon_putc(char c) {
  if (cols == 0) {
    return; /* never set up */
  }
  if (c == '\n' || c == '\r') {
    line_length = 0;
  } else if (line_length < (int)sizeof(line_start)) {
    line_start[line_length++] = c;
    if (line_length == 7 && !panic && panic_line()) {
      panic = 1;
      active = 1;
      ink = PANIC_INK;
      paper = PANIC_PAPER;
      clear();
      for (int i = 0; i < 7; ++i) {
        put(line_start[i]);
      }
      return;
    }
  }
  if (active) {
    put(c);
  }
}
