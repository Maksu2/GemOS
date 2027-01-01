#ifndef GEMOS_SHELL_H
#define GEMOS_SHELL_H

#include "../../gfx/icons.h"
#include "../../include/event.h"
#include "../../ui/menu.h"

/* Start and the clock. The gem that opens Start is in the dock. */
#define SHELL_PIN_COUNT 8

void shell_init(void);
void shell_render(gfx_context_t *ctx);
void shell_tick(void);
bool shell_event(event_t *event);
void shell_close(void);
void shell_toggle(void);
bool shell_is_open(void);

int shell_add_app(const char *id, const char *label, menu_action_t action);
void shell_rename_app(int index, const char *label);
void shell_add_system_item(const char *label, menu_action_t action);
void shell_note_recent(const char *path);
void shell_open_window_menu(menu_t *menu, int x, int title_bottom);
void shell_clock_damage(void);
const icon_t *shell_pin_icon(unsigned pin);
bool shell_pin_available(unsigned pin);
void shell_open_pin(unsigned pin);

/* "Wed, 23 Dec" in the chosen language, at least 32 bytes */
void shell_date_text(char *out, unsigned year, unsigned month, unsigned day);
#endif
