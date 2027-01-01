#include "cursor.h"
#include "../../drivers/vbe.h"
#include "../gfx/primitives.h"
#include "../include/irq.h"
#include "ui_scale.h"
#include <stddef.h>
#include <string.h>

/* Global Instance. The mouse IRQ handler moves it: access it from task
 * context with interrupts off. */
cursor_state_t cursor = {0, 0};

/* The backbuffer's context. The backbuffer holds the scene without the
 * cursor: a full frame takes the arrow along only for the copy to the
 * screen, so the backbuffer is also what lies under the arrow there. */
static gfx_context_t *cursor_ctx = NULL;

/* The cursor images: X is the black border, . the white fill, a space is
 * transparent. The hot spot is the pixel at the pointer's position. */
static const char *const arrow_rows[] = {
    "X           ", "XX          ", "X.X         ",
    "X..X        ", "X...X       ", "X....X      ",
    "X.....X     ", "X......X    ", "X.......X   ",
    "X........X  ", "X.....XXXX  ", "X..X..X     ",
    "X.X X..X    ", "XX  X..X    ", "X    X..X   ",
    "     X..X   ", "      XX    "};

/* left and right; turned on its side for up and down */
static const char *const resize_h_rows[] = {
    "   XXX     XXX   ",
    "  XX.X     X.XX  ",
    " XX..X     X..XX ",
    "XX...XXXXXXX...XX",
    "X...............X",
    "XX...XXXXXXX...XX",
    " XX..X     X..XX ",
    "  XX.X     X.XX  ",
    "   XXX     XXX   "};

/* top left and bottom right; mirrored for the other two corners */
static const char *const resize_d_rows[] = {
    "XXXXXXX        ",
    "X.....X        ",
    "X....XX        ",
    "X...XX         ",
    "X..X.XX        ",
    "X.XXX.XX       ",
    "XXX XX.XX      ",
    "     XX.XX     ",
    "      XX.XX XXX",
    "       XX.XXX.X",
    "        XX.X..X",
    "         XX...X",
    "        XX....X",
    "        X.....X",
    "        XXXXXXX"};

typedef struct {
  const char *const *rows;
  int w, h;         /* as drawn, after turning */
  int hot_x, hot_y; /* as drawn */
  bool turned;      /* drawn pixel (x, y) is rows[x][y] */
  bool mirrored;    /* drawn pixel (x, y) is rows[y][w - 1 - x] */
} cursor_image_t;

static const cursor_image_t cursor_images[] = {
    [CURSOR_ARROW] = {arrow_rows, 12, 17, 0, 0, false, false},
    [CURSOR_RESIZE_H] = {resize_h_rows, 17, 9, 8, 4, false, false},
    [CURSOR_RESIZE_V] = {resize_h_rows, 9, 17, 4, 8, true, false},
    [CURSOR_RESIZE_NWSE] = {resize_d_rows, 15, 15, 7, 7, false, false},
    [CURSOR_RESIZE_NESW] = {resize_d_rows, 15, 15, 7, 7, false, true},
};
#define CURSOR_MAX 17 /* no image is wider or taller */

static cursor_shape_t cursor_shape = CURSOR_ARROW;

/* Where the cursor is on the screen, in physical pixels, cut to the screen
 * (w = 0: not drawn yet) */
static rect_t shown;
/* The scene under the cursor while a full frame carries it (ui_scale 1 or
 * 2, kernel/kernel.c) */
static uint32_t under[CURSOR_MAX * 2 * CURSOR_MAX * 2];

void cursor_init(gfx_context_t *ctx) {
  cursor_ctx = ctx;
  /* Start in center */
  if (ctx) {
    int x = (int)(ctx->width / ui_scale) / 2;
    int y = (int)(ctx->height / ui_scale) / 2;
    uint32_t flags = irq_save();
    cursor.x = x;
    cursor.y = y;
    irq_restore(flags);
  }
}

static void cursor_position(int *cx, int *cy) {
  uint32_t flags = irq_save();
  *cx = cursor.x;
  *cy = cursor.y;
  irq_restore(flags);
}

bool cursor_set_shape(cursor_shape_t shape) {
  if (shape == cursor_shape) {
    return false;
  }
  cursor_shape = shape;
  return true;
}

/* The cursor's rectangle with the hot spot at logical (cx, cy), in
 * physical pixels, cut to the screen */
static rect_t cursor_rect_at(int cx, int cy) {
  const cursor_image_t *image = &cursor_images[cursor_shape];
  rect_t arrow = {(cx - image->hot_x) * ui_scale, (cy - image->hot_y) * ui_scale,
                  image->w * ui_scale, image->h * ui_scale};
  rect_t screen = {0, 0, (int)cursor_ctx->width, (int)cursor_ctx->height};
  rect_t out;

  rect_intersect(&arrow, &screen, &out); /* empty: w = 0 */
  return out;
}

static char pixel_at(const cursor_image_t *image, int x, int y) {
  if (x < 0 || y < 0 || x >= image->w || y >= image->h) return ' ';
  return image->turned ? image->rows[x][y] : image->mirrored ? image->rows[y][image->w - 1 - x] : image->rows[y][x];
}

/* The cursor with the hot spot at logical (cx, cy), drawn into a
 * screen-sized buffer. At twice the size a corner between two like
 * neighbours is filled, so that slanted edges have single steps. */
static void paint(uint32_t *framebuffer, int cx, int cy) {
  const cursor_image_t *image = &cursor_images[cursor_shape];
  int left = (cx - image->hot_x) * ui_scale, top = (cy - image->hot_y) * ui_scale;
  uint32_t stride = cursor_ctx->pitch / 4U;

  for (int y = 0; y < image->h; y++) {
    for (int x = 0; x < image->w; x++) {
      char up = pixel_at(image, x, y - 1), down = pixel_at(image, x, y + 1);
      char before = pixel_at(image, x - 1, y), after = pixel_at(image, x + 1, y);
      for (int i = 0; i < ui_scale * ui_scale; ++i) {
        int dx = i % ui_scale, dy = i / ui_scale;
        char pixel = pixel_at(image, x, y);
        if (ui_scale == 2) {
          char side = dx ? after : before, other = dx ? before : after;
          char edge = dy ? down : up, far = dy ? up : down;
          if (side == edge && side != far && edge != other) pixel = side;
        }
        int px = left + x * ui_scale + dx, py = top + y * ui_scale + dy;
        if (pixel == ' ' || px < 0 || py < 0 || px >= (int)cursor_ctx->width || py >= (int)cursor_ctx->height)
          continue;
        framebuffer[(uint32_t)py * stride + (uint32_t)px] = pixel == 'X' ? 0x000000 : 0xFFFFFF;
      }
    }
  }
}

void cursor_frame_begin(void) {
  uint32_t stride;
  rect_t r;
  int cx;
  int cy;

  if (!cursor_ctx)
    return;
  cursor_position(&cx, &cy);
  r = cursor_rect_at(cx, cy);
  if ((uint32_t)(r.w * r.h) > sizeof(under) / sizeof(under[0])) {
    r.w = 0; /* larger than any cursor: not drawn */
  }
  stride = cursor_ctx->pitch / 4U;
  for (int row = 0; row < r.h && r.w > 0; ++row) {
    memcpy(under + row * r.w,
           cursor_ctx->framebuffer + (uint32_t)(r.y + row) * stride +
               (uint32_t)r.x,
           (size_t)r.w * 4U);
  }
  if (r.w > 0) {
    paint(cursor_ctx->framebuffer, cx, cy);
  }
  shown = r;
}

void cursor_frame_end(void) {
  uint32_t stride;

  if (!cursor_ctx)
    return;
  stride = cursor_ctx->pitch / 4U;
  for (int row = 0; row < shown.h && shown.w > 0; ++row) {
    memcpy(cursor_ctx->framebuffer + (uint32_t)(shown.y + row) * stride +
               (uint32_t)shown.x,
           under + row * shown.w, (size_t)shown.w * 4U);
  }
}

bool cursor_overlaps(rect_t *physical) {
  rect_t intersection;
  return rect_intersect(&shown, physical, &intersection);
}

void cursor_move_on(uint32_t *screen) {
  if (!cursor_ctx)
    return;
  if (shown.w > 0) {
    /* the old arrow: that part of the frame again */
    vbe_put_rect(screen, cursor_ctx->framebuffer, cursor_ctx->pitch, shown.x,
                 shown.y, shown.w, shown.h);
  }
  /* the arrow into the backbuffer for a moment, that rectangle to the
   * screen in its format, and the backbuffer back as it was */
  cursor_frame_begin();
  if (shown.w > 0) {
    vbe_put_rect(screen, cursor_ctx->framebuffer, cursor_ctx->pitch, shown.x,
                 shown.y, shown.w, shown.h);
  }
  cursor_frame_end();
}
