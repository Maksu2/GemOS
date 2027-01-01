#ifndef GEMOS_SHEET_ABI_H
#define GEMOS_SHEET_ABI_H

#include <stdint.h>

/* A question over the program's window, or the system's Open and Save as.
 * GemOS draws it and takes the pointer and the keys until it is answered;
 * then the program gets GEMOS_WINDOW_ANSWER. One sheet a window.
 *   SYS_window_sheet(handle, const gemos_sheet_t *sheet), NULL takes it away
 *   SYS_window_answer(handle, char path[128]): the file that was chosen */

#define GEMOS_SHEET_ASK 0U
#define GEMOS_SHEET_OPEN 1U
#define GEMOS_SHEET_SAVE 2U

#define GEMOS_SHEET_BUTTONS 3U

typedef struct {
  uint32_t kind;
  uint32_t sign;    /* ASK: GEMOS_SIGN_* */
  uint32_t danger;  /* ASK: 1: the first button cannot be taken back */
  char title[96];
  char text[160];
  /* ASK: from the right, the one Enter takes first, the one Escape takes
   * last; empty ones are left out */
  char button[GEMOS_SHEET_BUTTONS][32];
  char path[128];   /* OPEN, SAVE: where to begin, a directory or a file */
  /* OPEN: the files to offer, as ".png.bmp"; empty: all.
   * SAVE: the endings to choose from, the first one is taken */
  char endings[32];
} gemos_sheet_t;

/* Event: GEMOS_WINDOW_ANSWER with the number of the button from 1, or 0
 * when it was cancelled (ASK with a last button: its number). Open and
 * Save as: 1 with a path to ask for, or 0. */

#endif
