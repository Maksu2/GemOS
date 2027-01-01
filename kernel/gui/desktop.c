#include "desktop.h"
#include "default_wallpaper.h"
#include "../include/gui_loop.h"
#include "../include/heap.h"
#include "../ui/ui_scale.h"
#include <stdbool.h>
#include <stddef.h>

/* No extra screen buffer. Keep only the bounded source and precompute the
 * cover crop and its two sample maps when the background changes. */
static uint32_t *wallpaper;
static uint32_t image_width;
static unsigned screen_width, screen_height;
static uint16_t horizontal[DESKTOP_MAX_WIDTH], vertical[DESKTOP_MAX_HEIGHT];
static bool wallpaper_supported;

void desktop_prepare(unsigned width, unsigned height) {
  screen_width = width;
  screen_height = height;
  wallpaper_supported = width && width <= DESKTOP_MAX_WIDTH &&
                        height && height <= DESKTOP_MAX_HEIGHT;
}

bool desktop_has_picture(void) { return wallpaper != NULL; }

void desktop_set_wallpaper(uint32_t *pixels, uint32_t width, uint32_t height) {
  if (wallpaper) {
    kfree(wallpaper);
  }
  wallpaper = pixels;
  image_width = width;
  if (pixels && wallpaper_supported) {
    uint32_t dx = (width << 16) / screen_width;
    uint32_t dy = (height << 16) / screen_height;
    uint32_t step = dx < dy ? dx : dy;
    uint32_t left = ((width << 16) - step * screen_width) / 2U + step / 2U;
    uint32_t top = ((height << 16) - step * screen_height) / 2U + step / 2U;
    for (unsigned x = 0; x < screen_width; ++x) {
      horizontal[x] = (left + step * x) >> 16;
    }
    for (unsigned y = 0; y < screen_height; ++y) {
      vertical[y] = (top + step * y) >> 16;
    }
  }
  kernel_request_redraw();
}

void desktop_draw(gfx_context_t *ctx) {
  if (!wallpaper || !wallpaper_supported) {
    default_wallpaper_draw(ctx);
    return;
  }
  const rect_t r = ctx->clip_rect;
  uint32_t *target = ctx->framebuffer + (size_t)r.y * (ctx->pitch / 4U);
  for (int y = r.y; y < r.y + r.h; ++y) {
    const uint32_t *source = wallpaper + vertical[y] * image_width;
    for (int x = r.x; x < r.x + r.w; ++x) {
      target[x] = source[horizontal[x]] & 0x00ffffffU;
    }
    target += ctx->pitch / 4U;
  }
}

void desktop_draw_small(gfx_context_t *ctx, rect_t r) {
  rect_t box = {r.x * ui_scale, r.y * ui_scale, r.w * ui_scale, r.h * ui_scale}, clip;
  if (!wallpaper || !rect_intersect(&box, &ctx->clip_rect, &clip)) return;
  for (int y = clip.y; y < clip.y + clip.h; ++y) {
    const uint32_t *source = wallpaper +
        vertical[(unsigned)(y - box.y) * screen_height / (unsigned)box.h] * image_width;
    uint32_t *row = ctx->framebuffer + y * (int)(ctx->pitch / 4U);
    for (int x = clip.x; x < clip.x + clip.w; ++x)
      row[x] = source[horizontal[(unsigned)(x - box.x) * screen_width / (unsigned)box.w]] & 0xffffffU;
  }
}
