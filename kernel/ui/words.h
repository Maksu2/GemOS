#ifndef UI_WORDS_H
#define UI_WORDS_H

#include <stdbool.h>

/* What the interface says is written in English in the code and marked with
 * T(): a byte 1 in front. Whatever draws or measures letters puts in the
 * chosen language (assets/words.tsv), so a change of language needs only a
 * new frame, and programs outside the kernel need no table. A name inside a
 * sentence stands behind a byte 2 and takes the place of the %:
 * T("Delete %?") "\2" name. */
#ifndef T
#define T(text) "\1" text
#endif

const char *ui_words(const char *text);
void ui_words_set(bool polish);
bool ui_words_polish(void);

#endif
