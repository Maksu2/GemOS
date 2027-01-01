#include "kit.h"
#include "palette.h"
#include "ui_scale.h"
#include "../gfx/primitives.h"

static rect_t inset(rect_t r, int x, int y) {
  return (rect_t){r.x + x, r.y + y, r.w - 2 * x, r.h - 2 * y};
}

static void focus_ring(gfx_context_t *ctx, rect_t r, int radius, unsigned look) {
  if (look & GEMOS_LOOK_FOCUS) ui_round_ring(ctx, inset(r, -3, -3), radius + 3, 2, UI_ACCENT);
}

static uint32_t faded(uint32_t color, unsigned look) {
  return look & GEMOS_LOOK_OFF ? ui_mix(ui_color(UI_PAPER), ui_color(color), 420) : color;
}

int ui_button_width(const char *text) {
  int w = font_text_width(text, UI_STRONG) + 26;
  return w < 64 ? 64 : w;
}

void ui_button(gfx_context_t *ctx, rect_t r, const char *text, unsigned look, int state) {
  unsigned kind = look & GEMOS_LOOK_KIND;
  uint32_t face, ink = UI_KNOB;
  if (look & GEMOS_LOOK_OFF) state = 0;
  if (kind == GEMOS_LOOK_MAIN) face = state ? UI_SOLID_HOVER : UI_SOLID;
  else if (kind == GEMOS_LOOK_RED) face = state ? UI_DANGER_HOVER : UI_DANGER;
  else {
    face = state > 1 ? UI_RING : state ? UI_BUTTON_HOVER : UI_BUTTON;
    ink = kind == GEMOS_LOOK_ASKS ? UI_ERROR : UI_INK;
  }
  if (kind == GEMOS_LOOK_MAIN || kind == GEMOS_LOOK_RED) ink = 0xffffff;
  focus_ring(ctx, r, UI_CONTROL_RADIUS, look);
  ui_round_fill(ctx, r, UI_CONTROL_RADIUS, faded(face, look));
  font_label(ctx, inset(r, 6, 0), text, UI_STRONG, ink == 0xffffff ? ink : faded(ink, look), 1);
}

static bool is_line(unsigned sign) { return sign >= GEMOS_SIGN_CLOSE; }

void ui_tool(gfx_context_t *ctx, rect_t r, unsigned sign, unsigned look, int state) {
  bool line = is_line(sign), chosen = (look & GEMOS_LOOK_CHOSEN) != 0;
  if (look & GEMOS_LOOK_OFF) state = 0;
  int radius = line ? r.h / 2 : UI_CONTROL_RADIUS;
  uint32_t ink = chosen ? UI_ACCENT : UI_INK;
  if (chosen) ui_round_fill(ctx, r, radius, UI_PICK);
  else if (state) ui_round_fill(ctx, r, radius, state > 1 ? UI_PRESS : UI_BUTTON_HOVER);
  int size = (line ? r.h * 64 : r.h * 58) / 100;
  sign_draw(ctx, r.x + (r.w - size) / 2, r.y + (r.h - size) / 2, size, sign, faded(ink, look));
}

void ui_row(gfx_context_t *ctx, rect_t r, unsigned look, int state) {
  if (look & GEMOS_LOOK_CHOSEN) ui_round_fill(ctx, r, UI_CONTROL_RADIUS, UI_PICK);
  else if (state) ui_round_fill(ctx, r, UI_CONTROL_RADIUS, UI_HOVER);
}

void ui_field(gfx_context_t *ctx, rect_t r, const char *text, unsigned look, int state) {
  bool focus = (look & GEMOS_LOOK_FOCUS) != 0, wrong = (look & GEMOS_LOOK_KIND) == GEMOS_LOOK_RED;
  ui_round_fill(ctx, r, UI_CONTROL_RADIUS, look & GEMOS_LOOK_OFF ? UI_SIDE : UI_FIELD);
  if (focus || wrong) ui_round_ring(ctx, r, UI_CONTROL_RADIUS, 2, wrong ? UI_DANGER : UI_ACCENT);
  else ui_round_ring(ctx, r, UI_CONTROL_RADIUS, 1, state ? UI_RING_HOVER : UI_RING);
  rect_t box = inset(r, 10, 0);
  if (look & GEMOS_LOOK_SEARCH) {
    sign_draw(ctx, r.x + 8, r.y + (r.h - 16) / 2, 16, GEMOS_SIGN_SEARCH, UI_MUTED);
    box.x += 19;
    box.w -= 19;
  }
  bool hint = (look & GEMOS_LOOK_HINT) != 0;
  int width = hint ? 0 : font_text_width(text, UI_TEXT);
  if (focus && (look & GEMOS_LOOK_CHOSEN) && width)
    ui_round_fill(ctx, (rect_t){box.x - 2, r.y + 5, (width < box.w ? width : box.w) + 4, r.h - 10},
                  3, UI_PICK);
  /* the end of a long text stays in view */
  gfx_context_t part = *ctx;
  rect_t in = {box.x * ui_scale, r.y * ui_scale, (box.w + 3) * ui_scale, r.h * ui_scale};
  if (!rect_intersect(&in, &ctx->clip_rect, &part.clip_rect)) return;
  int shift = focus && width > box.w ? width - box.w : 0;
  if (shift) font_label(&part, (rect_t){box.x - shift, box.y, width + 4, box.h}, text, UI_TEXT, UI_INK, 0);
  else font_label(&part, box, text, UI_TEXT, hint || look & GEMOS_LOOK_OFF ? UI_MUTED : UI_INK, 0);
  if (focus && !(look & GEMOS_LOOK_CHOSEN))
    gfx_fill_rect(&part, box.x + width - shift + (width ? 1 : 0), r.y + r.h / 2 - 8, 1, 16, UI_ACCENT);
}

void ui_segment(gfx_context_t *ctx, rect_t r, const char *text, unsigned look, int state) {
  /* one part; the ground under all of them is a UI_BUTTON box */
  bool chosen = (look & GEMOS_LOOK_CHOSEN) != 0;
  if (chosen) {
    rect_t raised = inset(r, 2, 2);
    ui_shadow(ctx, raised, 5, &ui_shadow_knob);
    ui_round_fill(ctx, raised, 5, UI_RAISED);
  }
  font_label(ctx, inset(r, 4, 0), text, chosen ? UI_STRONG : UI_TEXT,
             chosen || state ? UI_INK : UI_MUTED, 1);
}

void ui_switch(gfx_context_t *ctx, rect_t r, unsigned look, int state) {
  bool on = (look & GEMOS_LOOK_CHOSEN) != 0;
  rect_t box = {r.x, r.y + (r.h - 20) / 2, 34, 20};
  focus_ring(ctx, box, 10, look);
  ui_round_fill(ctx, box, 10, on ? (state ? UI_SOLID_HOVER : UI_SOLID) : state ? UI_RING_HOVER : UI_TRACK);
  ui_round_fill(ctx, (rect_t){box.x + (on ? 17 : 3), box.y + 3, 14, 14}, 7, 0xffffff);
}

void ui_check(gfx_context_t *ctx, rect_t r, const char *text, unsigned look, int state) {
  bool on = (look & GEMOS_LOOK_CHOSEN) != 0, round = (look & GEMOS_LOOK_ROUND) != 0;
  rect_t box = {r.x, r.y + (r.h - 16) / 2, 16, 16};
  int radius = round ? 8 : 4;
  focus_ring(ctx, box, radius, look);
  if (on) {
    ui_round_fill(ctx, box, radius, faded(state ? UI_SOLID_HOVER : UI_SOLID, look));
    if (round) ui_round_fill(ctx, inset(box, 5, 5), 3, 0xffffff);
    else sign_draw(ctx, box.x + 1, box.y + 1, 14, GEMOS_SIGN_CHECK, 0xffffff);
  } else {
    ui_round_fill(ctx, box, radius, UI_FIELD);
    ui_round_ring(ctx, box, radius, 1, state ? UI_RING_HOVER : UI_RING);
  }
  font_label(ctx, (rect_t){r.x + 25, r.y, r.w - 25, r.h}, text, UI_TEXT, faded(UI_INK, look), 0);
}

void ui_slider(gfx_context_t *ctx, rect_t r, unsigned promille, int state) {
  int y = r.y + r.h / 2, x = r.x + (int)((uint32_t)(r.w - 16) * promille / 1000U);
  (void)state;
  ui_round_fill(ctx, (rect_t){r.x + 8, y - 2, r.w - 16, 4}, 2, UI_TRACK);
  if (x > r.x + 4) ui_round_fill(ctx, (rect_t){r.x + 8, y - 2, x - r.x, 4}, 2, UI_SOLID);
  ui_shadow(ctx, (rect_t){x, y - 8, 16, 16}, 8, &ui_shadow_knob);
  ui_round_fill(ctx, (rect_t){x, y - 8, 16, 16}, 8, UI_RING);
  ui_round_fill(ctx, (rect_t){x + 1, y - 7, 14, 14}, 7, UI_KNOB);
}

void ui_progress(gfx_context_t *ctx, rect_t r, unsigned promille) {
  ui_round_fill(ctx, r, r.h / 2, UI_TRACK);
  int w = (int)((uint32_t)r.w * (promille > 1000U ? 1000U : promille) / 1000U);
  if (promille) ui_round_fill(ctx, (rect_t){r.x, r.y, w < r.h ? r.h : w, r.h}, r.h / 2, UI_SOLID);
}

void ui_pulldown(gfx_context_t *ctx, rect_t r, const char *text, unsigned look, int state) {
  ui_round_fill(ctx, r, UI_CONTROL_RADIUS, state || look & GEMOS_LOOK_CHOSEN ? UI_BUTTON_HOVER : UI_BUTTON);
  font_label(ctx, (rect_t){r.x + 10, r.y, r.w - 32, r.h}, text, UI_TEXT, UI_INK, 0);
  sign_draw(ctx, r.x + r.w - 22, r.y + (r.h - 16) / 2, 16, GEMOS_SIGN_DOWN, UI_MUTED);
}

void ui_rule(gfx_context_t *ctx, int x, int y, int w) { gfx_fill_rect(ctx, x, y, w, 1, UI_LINE); }

void ui_sheet(gfx_context_t *ctx, rect_t window, rect_t sheet) {
  ui_round_veil(ctx, window, 0, UI_SHADE, ui_dark() ? 128 : 51);
  ui_shadow(ctx, sheet, UI_SHEET_RADIUS, &ui_shadow_sheet);
  ui_round_fill(ctx, sheet, UI_SHEET_RADIUS, UI_PAPER);
  ui_round_ring(ctx, sheet, UI_SHEET_RADIUS, 1, UI_LINE);
}
