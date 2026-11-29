#ifndef TOPBAR_H
#define TOPBAR_H

#include "../../gfx/context.h"
#include "../../include/event.h"
#include "../../ui/menu.h"
#include <stdbool.h>

#define TOPBAR_HEIGHT 28

/* Initialize Top Bar state */
void topbar_init(void);

/* Render Top Bar to the given context */
void topbar_render(gfx_context_t *ctx);

/* The clock shows another minute than in the last frame drawn */
bool topbar_clock_changed(void);
/* An installed app at the end of the Apps menu (kernel/pkg/package.c):
 * returns its item index, -1 when the menu is full. */
int topbar_add_app(const char *label, menu_action_t action);
void topbar_rename_app(int index, const char *label);

/* An item at the end of the GemOS menu (the installer in setup mode). */
void topbar_add_system_item(const char *label, menu_action_t action);

/* Draw the topbar again in the next frame (kernel_damage) */
void topbar_damage(void);

/*
 * Handle input event.
 * Returns true if the event was consumed by the Top Bar.
 * Returns false if the event should act on the Desktop/Window Manager.
 */
bool topbar_handle_event(event_t *event);

#endif /* TOPBAR_H */
