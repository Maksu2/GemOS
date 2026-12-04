#ifndef GEMOS_CANVAS_H
#define GEMOS_CANVAS_H

#include "canvas_abi.h"
#include "window_abi.h"
#include "user_api.h"

typedef struct {
  uint32_t *pixels;
  int32_t width, height, stride; /* pitch in pixels, at least width */
} gemos_surface_t;

typedef struct {
  int32_t x, y;
} gemos_point_t;

static inline int32_t gemos_canvas_open(const char *title, uint32_t width,
                                        uint32_t height, uint32_t flags) {
  return gemos_syscall4(SYS_canvas_open, (uintptr_t)title, width, height, flags);
}

static inline int32_t gemos_canvas_submit(int32_t handle,
                                          const gemos_canvas_update_t *update) {
  return gemos_syscall2(SYS_canvas_present, (uintptr_t)handle, (uintptr_t)update);
}

/* See window_abi.h for pointer and resize records. A finite wait gives 0
 * when the timer expires; gemos_ticks_ms() then gives the animation clock. */
static inline int32_t gemos_canvas_wait(int32_t handle, gemos_console_event_t *event,
                                       uint32_t timeout_ms) {
  return gemos_console_wait_event(handle, event, timeout_ms);
}

int32_t gemos_canvas_present(int32_t handle, const gemos_surface_t *s,
                             gemos_canvas_rect_t rect);
int32_t gemos_draw_text(const gemos_surface_t *s, gemos_point_t at,
                        const char *text, uint32_t size, uint32_t color);
void gemos_draw_fill(const gemos_surface_t *s, gemos_canvas_rect_t rect, uint32_t color);
void gemos_draw_round(const gemos_surface_t *s, gemos_canvas_rect_t rect,
                       int32_t radius, uint32_t color);
/* Line and ellipse endpoints, and the rectangle's dimensions, are in pixels.
 * Drawing clips to the surface. Stroke thickness is 1 to 32 pixels. */
void gemos_draw_line(const gemos_surface_t *s, gemos_point_t a, gemos_point_t b,
                     int32_t thickness, uint32_t color);
void gemos_draw_rect(const gemos_surface_t *s, gemos_canvas_rect_t rect,
                     int32_t thickness, uint32_t color);
void gemos_draw_ellipse(const gemos_surface_t *s, gemos_point_t a, gemos_point_t b,
                        int32_t thickness, uint32_t color);
/* Four-connected fill. Returns GEMOS_ERR_NOMEM before modifying any pixel. */
int32_t gemos_draw_flood(const gemos_surface_t *s, gemos_point_t seed, uint32_t color,
                        gemos_canvas_rect_t *changed);
/* Copies a clipped source rectangle. Aliasing source and destination is
 * supported for identical row strides. */
void gemos_draw_blit(const gemos_surface_t *dst, gemos_point_t at,
                     const gemos_surface_t *src, gemos_canvas_rect_t rect);

#endif
