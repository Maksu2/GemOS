#ifndef UI_THEME_H
#define UI_THEME_H

/* Colours are names of places in the palette (kernel/ui/palette.c), not
 * colours: 0xFE and a number. Whatever draws looks the name up, so changing
 * the colour of the system needs only a new frame. Programs send the same
 * names with their drawing commands; the Makefile turns this file into the
 * Rust module gemos::theme. */
#define UI_PAPER 0xFE000000          /* a window */
#define UI_SIDE 0xFE000001           /* a side list, a quiet ground */
#define UI_INK 0xFE000002
#define UI_MUTED 0xFE000003          /* text of less weight */
#define UI_LINE 0xFE000004           /* edges and rules */
#define UI_HOVER 0xFE000005          /* a row under the pointer */
#define UI_PRESS 0xFE000006
#define UI_PICK 0xFE000007           /* the chosen row */
#define UI_ACCENT 0xFE000008         /* the colour of the system, for text and signs */
#define UI_SOLID 0xFE000009          /* the same under white text */
#define UI_SOLID_HOVER 0xFE00000A
#define UI_FIELD 0xFE00000B
#define UI_ERROR 0xFE00000C
#define UI_TOP 0xFE00000D            /* the desktop above and below */
#define UI_BOTTOM 0xFE00000E
#define UI_SHADE 0xFE00000F          /* shadows */
#define UI_BUTTON 0xFE000010
#define UI_BUTTON_HOVER 0xFE000011
#define UI_RING 0xFE000012           /* around a field */
#define UI_RING_HOVER 0xFE000013
#define UI_TRACK 0xFE000014          /* of a slider, a switch that is off */
#define UI_KNOB 0xFE000015
#define UI_RAISED 0xFE000016         /* the chosen part of a segmented control */
#define UI_DOCK 0xFE000017
#define UI_DANGER 0xFE000018         /* a red button under white text */
#define UI_DANGER_HOVER 0xFE000019
#define UI_NIGHT 0xFE00001A          /* Terminal: always dark */
#define UI_NIGHT_INK 0xFE00001B
#define UI_NIGHT_MUTED 0xFE00001C
#define UI_NIGHT_ACCENT 0xFE00001D
#define UI_NIGHT_ERROR 0xFE00001E
#define UI_NIGHT_PICK 0xFE00001F
#define UI_COLORS 32

/* Letters: the size in points, and the strong cut of 13. 15 and 20 exist
 * only as titles. */
#define UI_SMALL 12
#define UI_TEXT 13
#define UI_BODY 14
#define UI_LARGE 16
#define UI_STRONG 269 /* 256 + 13 */
#define UI_TITLE 15
#define UI_HEAD 20

#define UI_BAR_HEIGHT 40
#define UI_ROW_HEIGHT 32
#define UI_CONTROL_HEIGHT 28
#define UI_CONTROL_RADIUS 7
#define UI_DOCK_RADIUS 16
#define UI_SHEET_RADIUS 14

/* What the programs of GemOS 1.1 call them */
#define UI_CHROME UI_PAPER
#define UI_PAPER_SHADED UI_SIDE
#define UI_PANEL UI_PAPER
#define UI_RULE UI_LINE
#define UI_FRAME UI_LINE
#define UI_SELECTION UI_PICK
#define UI_SELECTION_INK UI_INK
#define UI_GHOST_HEIGHT 32
#define UI_GHOST_RADIUS 7
#define UI_PILL_RADIUS 9
#define UI_PILL_PADDING 2
#define UI_PILL_ITEM_HEIGHT 28
#define UI_COMMAND_HEIGHT 44
#define UI_STATUS_HEIGHT 28

#endif
