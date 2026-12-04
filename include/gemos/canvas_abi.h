#ifndef GEMOS_CANVAS_ABI_H
#define GEMOS_CANVAS_ABI_H

#include <stdint.h>

#define GEMOS_CANVAS_MAX_WIDTH 1024U
#define GEMOS_CANVAS_MAX_HEIGHT 768U
/* The low bits of the open flags are a GEMOS_ICON_* ID. */
#define GEMOS_CANVAS_FIXED_WINDOW 0x80000000U

/* Key down uses GEMOS_CONSOLE_EVENT_KEY. Both include the character and
 * modifiers. The scan code has GEMOS_CANVAS_SCAN_EXTENDED for Set 1 E0. */
#define GEMOS_CANVAS_KEY_UP 10U
#define GEMOS_CANVAS_SCAN_EXTENDED 0x100U

typedef struct {
  int32_t x, y, w, h;
} gemos_canvas_rect_t;

/* A packed 0x00RRGGBB rectangle, with optional padding between rows.
 * pixels points to the first pixel of the rectangle, not the whole image. */
typedef struct {
  const uint32_t *pixels;
  uint32_t stride; /* pixels between source rows */
  gemos_canvas_rect_t rect; /* destination relative to the canvas */
} gemos_canvas_update_t;

typedef struct {
  uint32_t *pixels;
  uint32_t width, height, stride; /* stride in pixels */
  int32_t x, y;
  uint32_t size, color;
  const char *text;
} gemos_canvas_text_t;

#endif
