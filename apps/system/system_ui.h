#ifndef SYSTEM_UI_H
#define SYSTEM_UI_H

#include "../../kernel/app/app.h"

void system_open(app_t *app, window_t **window, int width, int height);
void system_text(window_t *window, int x, int y, const char *text, uint32_t color);
void system_fill(window_t *window, int x, int y, int w, int h, uint32_t color);
void system_button(window_t *window, int x, int y, int w, const char *label);
int system_click(window_t *window, const event_t *event, int *x, int *y);
char *system_append(char *end, const char *text);
char *system_number(char *end, uint32_t number, unsigned base, unsigned digits);
char *system_mib(char *end, uint32_t kib);
void task_manager_register(void);
void hardware_info_register(void);
void date_time_register(void);
void wallpaper_settings_register(void);

#endif
