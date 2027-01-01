#ifndef UI_PALETTE_H
#define UI_PALETTE_H

#include "theme.h"
#include <stdbool.h>
#include <stdint.h>

#define UI_STONES 6 /* Emerald, Sapphire, Ruby, Amethyst, Amber, Onyx */

extern uint32_t ui_palette[UI_COLORS];

static inline bool ui_is_name(uint32_t color) { return (color >> 5) == (UI_PAPER >> 5); }

/* A name of theme.h as 0xRRGGBB; a colour stays as it is. */
static inline uint32_t ui_color(uint32_t color) {
  return ui_is_name(color) ? ui_palette[color & 31U] : color;
}

uint32_t ui_mix(uint32_t a, uint32_t b, int t); /* t: 0..1000 from a to b */
void ui_palette_set(unsigned stone, bool dark);
unsigned ui_stone(void);
bool ui_dark(void);
/* The desktop colour of a stone, for the choice in Settings */
uint32_t ui_stone_color(unsigned stone);

#endif
