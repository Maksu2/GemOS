#ifndef UI_CHOICES_H
#define UI_CHOICES_H

#include <stdbool.h>

/* The colour, the brightness and the language: read at the start from
 * /System.cfg, changed at once everywhere, then written by the disk queue. */
void ui_choices_load(void);
void ui_choose_stone(unsigned stone);
void ui_choose_dark(bool dark);
void ui_choose_polish(bool polish);

#endif
