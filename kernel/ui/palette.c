#include "palette.h"

/* docs/design/page/look.js: STONES and palette() */
static const struct { uint32_t top, bottom, tint, light; } stones[UI_STONES] = {
    {0x0f7c61, 0x064a3a, 0x0b7a5e, 0x5dd3aa}, {0x2c5fd4, 0x14357f, 0x2558cf, 0x8fb2ff},
    {0xb82753, 0x6d0f2f, 0xbd2450, 0xff9cb4}, {0x7146bd, 0x3f2176, 0x6d3fc0, 0xc5a8ff},
    {0xbd7010, 0x7a3f05, 0x9c5606, 0xffc46e}, {0x414859, 0x1c202a, 0x414a5e, 0xb7bfd2},
};

uint32_t ui_palette[UI_COLORS];
static unsigned stone_now;
static bool dark_now;

uint32_t ui_mix(uint32_t a, uint32_t b, int t) {
  uint32_t out = 0;
  for (int shift = 0; shift <= 16; shift += 8) {
    int x = (int)(a >> shift & 255U), y = (int)(b >> shift & 255U);
    out |= (uint32_t)((x * 1000 + (y - x) * t + 500) / 1000) << shift;
  }
  return out;
}

static void set(uint32_t name, uint32_t color) { ui_palette[name & 31U] = color; }

void ui_palette_set(unsigned stone, bool dark) {
  if (stone >= UI_STONES) stone = 0;
  stone_now = stone;
  dark_now = dark;
  uint32_t top = stones[stone].top, bottom = stones[stone].bottom;
  uint32_t tint = stones[stone].tint, light = stones[stone].light;
  uint32_t body = dark ? ui_mix(0x1c1f20, bottom, 120) : 0xffffff;
  uint32_t side = dark ? ui_mix(0x25292a, bottom, 140) : ui_mix(0xf5f6f6, tint, 30);
  uint32_t line = dark ? 0xffffff : ui_mix(0x0c1412, bottom, 300);
  int hover = dark ? 70 : 55;
  uint32_t solid = dark ? ui_mix(tint, 0xffffff, 40) : tint;

  set(UI_PAPER, body);
  set(UI_SIDE, side);
  set(UI_INK, dark ? 0xf2f5f4 : ui_mix(0x15191b, bottom, 200));
  set(UI_MUTED, dark ? 0xb2bcb8 : ui_mix(0x5c6568, bottom, 120));
  set(UI_LINE, ui_mix(body, line, dark ? 110 : 120));
  set(UI_HOVER, ui_mix(body, line, hover));
  set(UI_PRESS, ui_mix(body, line, hover * 2));
  set(UI_PICK, dark ? ui_mix(body, tint, 500) : ui_mix(0xffffff, tint, 135));
  set(UI_ACCENT, dark ? light : tint);
  set(UI_SOLID, solid);
  set(UI_SOLID_HOVER, ui_mix(solid, 0, 90));
  set(UI_FIELD, dark ? ui_mix(0x15181a, bottom, 100) : 0xffffff);
  set(UI_ERROR, dark ? 0xff8d86 : 0xb92f2f);
  set(UI_TOP, dark ? ui_mix(bottom, 0, 300) : top);
  set(UI_BOTTOM, dark ? ui_mix(bottom, 0, 660) : bottom);
  set(UI_SHADE, ui_mix(bottom, 0, 720));
  set(UI_BUTTON, ui_mix(body, line, hover * 13 / 10));
  set(UI_BUTTON_HOVER, ui_mix(body, line, hover * 24 / 10));
  set(UI_RING, ui_mix(body, line, 200));
  set(UI_RING_HOVER, ui_mix(body, line, 320));
  set(UI_TRACK, ui_mix(body, line, dark ? 240 : 200));
  set(UI_KNOB, dark ? 0xe9eeec : 0xffffff);
  set(UI_RAISED, dark ? ui_mix(side, 0xffffff, 140) : 0xffffff);
  set(UI_DOCK, dark ? side : 0xffffff);
  set(UI_DANGER, 0xcf3f3f);
  set(UI_DANGER_HOVER, ui_mix(0xcf3f3f, 0, 90));

  uint32_t night = ui_mix(0x0a1210, bottom, 300);
  set(UI_NIGHT, night);
  set(UI_NIGHT_INK, 0xf2f5f4);
  set(UI_NIGHT_MUTED, 0xb2bcb8);
  set(UI_NIGHT_ACCENT, light);
  set(UI_NIGHT_ERROR, 0xff8d86);
  set(UI_NIGHT_PICK, ui_mix(night, tint, 600));
}

unsigned ui_stone(void) { return stone_now; }
bool ui_dark(void) { return dark_now; }
uint32_t ui_stone_color(unsigned stone) { return stones[stone % UI_STONES].tint; }
