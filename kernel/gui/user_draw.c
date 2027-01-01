#include "user_draw.h"
#include "wm/wm.h"
#include "../gfx/font/font.h"
#include "../gfx/icons.h"
#include "../ui/kit.h"
#include "../ui/palette.h"
#include "../ui/ui_scale.h"
#include <string.h>
#include "../gfx/primitives.h"
#include "../ui/theme.h"
#include "../ui/round.h"

const icon_t *user_draw_icon(uint32_t id) {
  switch (id) {
  case GEMOS_ICON_FOLDER: return &icon_folder;
  case GEMOS_ICON_TEXT: return &icon_textfile;
  case GEMOS_ICON_PROGRAM: return &icon_terminal;
  case GEMOS_ICON_FILE: return &icon_generic_file;
  case GEMOS_ICON_PACKAGE: return &icon_package;
  case GEMOS_ICON_FLOPPY: return &icon_floppy;
  case GEMOS_ICON_SYSTEM: return &icon_system;
  case GEMOS_ICON_VERSIONS: return &icon_versions;
  case GEMOS_ICON_SETUP: return &icon_setup;
  case GEMOS_ICON_DISK: return &icon_disk;
  case GEMOS_ICON_CD: return &icon_cd;
  case GEMOS_ICON_PAINT: return &icon_paint;
  case GEMOS_ICON_PHOTOS: return &icon_photos;
  case GEMOS_ICON_RICH_TEXT: return &icon_richtext;
  case GEMOS_ICON_USB: return &icon_usb;
  default: return 0;
  }
}

bool user_draw_valid(const gemos_draw_command_t *commands, uint32_t count) {
  for (uint32_t i = 0; i < count; ++i) {
    const gemos_draw_command_t *cmd = &commands[i];
    if (cmd->x < 0 || cmd->y < 0 || cmd->w < 0 || cmd->h < 0 ||
        (uint32_t)cmd->x > GEMOS_WINDOW_LIMIT || (uint32_t)cmd->y > GEMOS_WINDOW_LIMIT ||
        (uint32_t)cmd->w > GEMOS_WINDOW_LIMIT || (uint32_t)cmd->h > GEMOS_WINDOW_LIMIT ||
        (cmd->kind != GEMOS_DRAW_CANVAS && cmd->color > 0xffffffU && !ui_is_name(cmd->color))) {
      return false;
    }
    switch (cmd->kind) {
    case GEMOS_DRAW_FILL:
    case GEMOS_DRAW_FRAME:
    case GEMOS_DRAW_CHROME:
    case GEMOS_DRAW_GHOST:
      if (!cmd->w || !cmd->h) return false;
      break;
    case GEMOS_DRAW_ROUND:
      if (!cmd->w || !cmd->h || cmd->value < 1 || cmd->value > 19) return false;
      break;
    case GEMOS_DRAW_TEXT:
      if (!cmd->w || (cmd->value & 255U) < 10 || (cmd->value & 255U) > 24 || cmd->value > 511U ||
          cmd->text[GEMOS_DRAW_TEXT_BYTES - 1] != '\0') return false;
      break;
    case GEMOS_DRAW_ICON:
      if (!user_draw_icon(cmd->value)) return false;
      break;
    case GEMOS_DRAW_LABEL:
      if ((cmd->value & 255U) < 10 || (cmd->value & 255U) > 24 || cmd->value > 2047U ||
          cmd->text[GEMOS_DRAW_TEXT_BYTES - 1] != '\0') return false;
      break;
    case GEMOS_DRAW_SIGN:
      if (!cmd->w || cmd->w > 128 || (cmd->value & 255U) >= GEMOS_SIGN_COUNT || cmd->value > 511U) return false;
      break;
    case GEMOS_DRAW_TOOL:
      if (!cmd->w || !cmd->h || cmd->value > GEMOS_LOOK_ALL || cmd->color >= GEMOS_SIGN_COUNT) return false;
      break;
    case GEMOS_DRAW_SLIDER:
    case GEMOS_DRAW_PROGRESS:
      if (!cmd->w || !cmd->h || cmd->value > 1000U) return false;
      break;
    case GEMOS_DRAW_RING:
      if (!cmd->w || !cmd->h || cmd->value > 19U) return false;
      break;
    case GEMOS_DRAW_CANVAS:
    case GEMOS_DRAW_VEIL:
      if (!cmd->w || !cmd->h || cmd->value > 255U) return false;
      break;
    default:
      if (cmd->kind < GEMOS_DRAW_BUTTON || cmd->kind > GEMOS_DRAW_LAST || !cmd->w || !cmd->h ||
          cmd->value > GEMOS_LOOK_ALL || cmd->text[GEMOS_DRAW_TEXT_BYTES - 1] != '\0') return false;
      break;
    }
  }
  return true;
}

/* The controls that answer to the pointer */
static bool user_draw_answers(const gemos_draw_command_t *c) {
  if (c->kind == GEMOS_DRAW_GHOST || c->kind == GEMOS_DRAW_SLIDER) return true;
  return c->kind >= GEMOS_DRAW_BUTTON && c->kind <= GEMOS_DRAW_PULLDOWN &&
         c->kind != GEMOS_DRAW_PROGRESS && !(c->value & GEMOS_LOOK_OFF);
}

rect_t user_draw_hover(const window_t *win, const gemos_draw_command_t *commands,
                       uint32_t count, int x, int y) {
  for (uint32_t i = count; i-- > 0;) {
    const gemos_draw_command_t *c = &commands[i];
    if (c->kind == GEMOS_DRAW_SHEET) break; /* nothing under a question answers */
    if (user_draw_answers(c)) {
      rect_t r = {win->client_rect.x + c->x, win->client_rect.y + c->y, c->w, c->h};
      if (rect_contains(&r, x, y)) return r;
    }
  }
  return (rect_t){0};
}

static void draw_pixels(gfx_context_t *ctx, rect_t r, uint32_t from, const uint32_t *pixels,
                        uint32_t width, uint32_t height) {
  uint32_t left = from & 0xffffU, top = from >> 16;
  if (!pixels || left >= width || top >= height) return;
  if ((uint32_t)r.w > width - left) r.w = (int)(width - left);
  if ((uint32_t)r.h > height - top) r.h = (int)(height - top);
  rect_t box = {r.x * ui_scale, r.y * ui_scale, r.w * ui_scale, r.h * ui_scale}, clip;
  if (!rect_intersect(&box, &ctx->clip_rect, &clip)) return;
  for (int y = clip.y; y < clip.y + clip.h; ++y) {
    const uint32_t *source = pixels + (top + (uint32_t)(y - box.y) / (uint32_t)ui_scale) * width + left;
    uint32_t *row = ctx->framebuffer + y * (int)(ctx->pitch / 4U);
    if (ui_scale == 1) memcpy(row + clip.x, source + clip.x - box.x, (size_t)clip.w * 4U);
    else for (int x = clip.x; x < clip.x + clip.w; ++x) row[x] = source[(x - box.x) / ui_scale];
  }
}

/* WM sets the client clip before calling this. The retained commands are
 * in logical pixels, so moving a window never reads the process's memory. */
void user_draw_render(window_t *win, const gemos_draw_command_t *commands,
                      uint32_t count, const uint32_t *pixels, uint32_t width, uint32_t height) {
  gfx_context_t *ctx = &win->ctx;
  rect_t client = win->client_rect;
  gfx_fill_rect(ctx, client.x, client.y, client.w, client.h, UI_PAPER);
  for (uint32_t i = 0; i < count; ++i) {
    const gemos_draw_command_t *cmd = &commands[i];
    int x = client.x + cmd->x;
    int y = client.y + cmd->y;
    rect_t r = {x, y, cmd->w, cmd->h};
    int state = user_draw_answers(cmd) && wm_client_hovered(win, r) ? wm_pressed(win) ? 2 : 1 : 0;
    switch (cmd->kind) {
    case GEMOS_DRAW_FILL:
      gfx_fill_rect(ctx, x, y, cmd->w, cmd->h, cmd->color);
      break;
    case GEMOS_DRAW_CHROME:
      gfx_fill_rect(ctx, x, y, cmd->w, cmd->h, UI_CHROME);
      break;
    case GEMOS_DRAW_GHOST:
      if (state) ui_round_fill(ctx, r, UI_GHOST_RADIUS, UI_HOVER);
      break;
    case GEMOS_DRAW_BUTTON: ui_button(ctx, r, cmd->text, cmd->value, state); break;
    case GEMOS_DRAW_TOOL: ui_tool(ctx, r, cmd->color, cmd->value, state); break;
    case GEMOS_DRAW_ROW: ui_row(ctx, r, cmd->value, state); break;
    case GEMOS_DRAW_FIELD: ui_field(ctx, r, cmd->text, cmd->value, state); break;
    case GEMOS_DRAW_SEGMENT: ui_segment(ctx, r, cmd->text, cmd->value, state); break;
    case GEMOS_DRAW_SWITCH: ui_switch(ctx, r, cmd->value, state); break;
    case GEMOS_DRAW_CHECK: ui_check(ctx, r, cmd->text, cmd->value, state); break;
    case GEMOS_DRAW_SLIDER: ui_slider(ctx, r, cmd->value, state); break;
    case GEMOS_DRAW_PROGRESS: ui_progress(ctx, r, cmd->value); break;
    case GEMOS_DRAW_PULLDOWN: ui_pulldown(ctx, r, cmd->text, cmd->value, state); break;
    case GEMOS_DRAW_LABEL:
      font_label(ctx, r, cmd->text, (int)(cmd->value & 511U), cmd->color,
                 cmd->value & GEMOS_TEXT_RIGHT ? 2 : cmd->value & GEMOS_TEXT_MIDDLE ? 1 : 0);
      break;
    case GEMOS_DRAW_SIGN:
      if (cmd->value & GEMOS_SIGN_COLOR) sign_draw_color(ctx, x, y, cmd->w, cmd->value & 255U);
      else sign_draw(ctx, x, y, cmd->w, cmd->value, cmd->color);
      break;
    case GEMOS_DRAW_RING: ui_round_ring(ctx, r, (int)cmd->value, 1, cmd->color); break;
    case GEMOS_DRAW_CANVAS: draw_pixels(ctx, r, cmd->color, pixels, width, height); break;
    case GEMOS_DRAW_VEIL: ui_round_veil(ctx, r, 0, cmd->color, (uint8_t)cmd->value); break;
    case GEMOS_DRAW_SHEET: ui_sheet(ctx, win->frame_rect, r); break;
    case GEMOS_DRAW_FRAME:
      gfx_draw_rect(ctx, x, y, cmd->w, cmd->h, cmd->color);
      break;
    case GEMOS_DRAW_ROUND:
      ui_round_fill(ctx, (rect_t){x, y, cmd->w, cmd->h}, (int)cmd->value, cmd->color);
      break;
    case GEMOS_DRAW_TEXT:
      font_draw_text_fit(ctx, x, y, cmd->text, (int)cmd->value, cmd->color, cmd->w);
      break;
    case GEMOS_DRAW_ICON:
      sign_draw(ctx, x, y, 16, user_draw_icon(cmd->value)->sign, cmd->color);
      break;
    }
  }
}
