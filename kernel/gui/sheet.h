#ifndef GUI_SHEET_H
#define GUI_SHEET_H

#include "window/window.h"
#include "../include/event.h"
#include <gemos/sheet_abi.h>

/* The answer: GEMOS_WINDOW_ANSWER's number; path for Open and Save as. */
typedef void (*sheet_answer_t)(window_t *owner, uint32_t answer, const char *path);

int sheet_open(window_t *owner, const gemos_sheet_t *sheet, sheet_answer_t answer);
void sheet_close(window_t *owner);
/* The window manager: where it is now (w is 0 without one), its drawing
 * after the window's and the events meant for it. */
rect_t sheet_area(const window_t *owner);
void sheet_render(window_t *owner);
void sheet_event(window_t *owner, const event_t *event);

#endif
