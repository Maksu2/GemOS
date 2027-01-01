#ifndef SYSTEM_ZONES_H
#define SYSTEM_ZONES_H

/* Programs in the kernel draw at once: every frame runs their drawing
 * again, and each control tells where it is as it is drawn. What the
 * pointer meets is looked up in the same list, so a control cannot be drawn
 * in one place and answer in another. */

#include "../../kernel/app/app.h"
#include "../../kernel/ui/kit.h"
#include "../../kernel/ui/words.h"

#define ZONES_MAX 72

typedef struct {
  window_t *window;
  struct { rect_t r; int id; } list[ZONES_MAX];
  int count, hot, held;
} zones_t;

/* At the start of each drawing */
void zones_begin(zones_t *z, window_t *window);
/* Returns how the control looks: 0, 1 under the pointer, 2 pressed */
int zones_add(zones_t *z, int id, rect_t r);
/* Draws the controls anew that the pointer left and reached. Returns the
 * control that was clicked (pressed and let go on it), or 0. */
int zones_event(zones_t *z, const event_t *event);
/* The control at a point, 0 for none */
int zones_at(const zones_t *z, int x, int y);
bool zones_bar_control(const zones_t *z, int x, int y);

/* A new window of a program in the kernel in the middle of the screen; the
 * old one in front if it is open. */
window_t *system_open(app_t *app, window_t **window, const char *title, int width, int height,
                      uint32_t flags);
char *system_append(char *end, const char *text);
char *system_number(char *end, uint32_t number, unsigned base, unsigned digits);
/* "3,1 GB", "159 MB" */
char *system_size(char *end, uint32_t kib);

/* Words broken into lines; returns where the next paragraph begins */
int system_paragraph(gfx_context_t *ctx, int x, int y, int width, int pace, const char *text,
                     int size, uint32_t color);
/* A question over the window, answered by ZONE_YES and ZONE_NO. Drawn last. */
enum { ZONE_YES = 1000, ZONE_NO = 1001 };
void system_question(zones_t *z, unsigned sign, bool red, const char *title, const char *text,
                     const char *yes);

void task_manager_register(void);
void settings_register(void);

#endif
