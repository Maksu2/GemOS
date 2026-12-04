#ifndef GEMOS_SHELL_H
#define GEMOS_SHELL_H

#include "../../gfx/icons.h"
#include "../../include/event.h"
#include "../../ui/menu.h"

#define SHELL_PIN_COUNT 7
#define SHELL_TASKS_LEFT 52
#define SHELL_TRAY_WIDTH 116

void shell_init(void);
void shell_render(gfx_context_t *ctx);
void shell_tick(void);
bool shell_event(event_t *event);
void shell_close(void);

int shell_add_app(const char *id, const char *label, menu_action_t action);
void shell_rename_app(int index, const char *label);
void shell_add_system_item(const char *label, menu_action_t action);
void shell_note_recent(const char *path);
void shell_open_window_menu(menu_t *menu, int x, int title_bottom);
void shell_clock_damage(void);
const icon_t *shell_pin_icon(unsigned pin);
const char *shell_pin_label(unsigned pin);
bool shell_pin_available(unsigned pin);
void shell_open_pin(unsigned pin);

#endif
