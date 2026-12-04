#ifndef UI_CURSOR_H
#define UI_CURSOR_H

#include "../gfx/context.h"
#include <stdbool.h>
#include <stdint.h>

/* Global Cursor State - Single Source of Truth */
typedef struct {
  int x;
  int y;
} cursor_state_t;

/* The global cursor instance */
extern cursor_state_t cursor;

/* Initialize cursor system */
void cursor_init(gfx_context_t *ctx);

/* What the pointer looks like: the arrow, or a double arrow over a window
 * edge or corner that resizes the window. */
typedef enum {
  CURSOR_ARROW = 0,
  CURSOR_RESIZE_H,    /* left or right edge */
  CURSOR_RESIZE_V,    /* top or bottom edge */
  CURSOR_RESIZE_NWSE, /* top left or bottom right corner */
  CURSOR_RESIZE_NESW, /* top right or bottom left corner */
} cursor_shape_t;

/* The shape drawn from the next frame on; true if it changed, and the
 * cursor then has to be drawn again. */
bool cursor_set_shape(cursor_shape_t shape);

/* A full frame takes the cursor along: cursor_frame_begin() draws it into
 * the finished frame in the backbuffer, keeping the scene under it, and
 * cursor_frame_end(), after the copy to the screen, puts the scene back.
 * The backbuffer never keeps the cursor. */
void cursor_frame_begin(void);
void cursor_frame_end(void);

/* Only the cursor moved: on the screen (the visible frame, screen sized),
 * the old arrow gives way to the scene from the backbuffer and the arrow
 * is drawn where the cursor is now. Needs the backbuffer to hold the
 * frame on the screen, i.e. no full frame drawn but not yet shown. */
void cursor_move_on(uint32_t *screen);
bool cursor_overlaps(rect_t *physical);

#endif
