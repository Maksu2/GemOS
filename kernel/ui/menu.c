#include "menu.h"
#include "../../drivers/serial.h"
#include "../gfx/font/font.h"
#include "../gfx/primitives.h"

#include "../gui/wm/wm.h"
#include "../include/gui_loop.h"
#include "theme.h"
#include "kit.h"
#include "round.h"
#include <gemos/console_abi.h>
#include <string.h>
#include "words.h"
#include <stddef.h>

/* Global active menu */
static menu_t *active_menu = NULL;
static menu_t context_menu;
static struct window *context_owner;
static uint32_t context_items[MAX_MENU_ITEMS];
static menu_context_action_t context_action;

/* Pool of menus */
static menu_t menu_pool[16];
static int menu_pool_count = 0;

void menu_init(void) {
  active_menu = NULL;
  context_owner = NULL;
  menu_pool_count = 0;
}

menu_t *menu_create(void) {
  if (menu_pool_count >= 16)
    return NULL;
  menu_t *m = &menu_pool[menu_pool_count++];
  m->item_count = 0;
  m->visible = false;
  m->hover_index = -1;
  m->width = MENU_WIDTH;

  /* Default title */
  m->title[0] = 'M';
  m->title[1] = 'e';
  m->title[2] = 'n';
  m->title[3] = 'u';
  m->title[4] = '\0';

  return m;
}

void menu_set_title(menu_t *menu, const char *title) {
  if (!menu || !title)
    return;
  int i = 0;
  while (title[i] && i < 15) {
    menu->title[i] = title[i];
    i++;
  }
  menu->title[i] = '\0';
}

void menu_add_item(menu_t *menu, const char *label, menu_action_t action) {
  if (!menu || menu->item_count >= MAX_MENU_ITEMS)
    return;

  /* Simple string copy */
  int i = 0;
  while (label[i] && i < 31) {
    menu->items[menu->item_count].label[i] = label[i];
    i++;
  }
  menu->items[menu->item_count].label[i] = '\0';

  menu->items[menu->item_count].action = action;
  menu->item_count++;

  /* Recalculate height */
  menu->height = menu->item_count * MENU_ITEM_HEIGHT + 2 * MENU_PAD;
}

static void menu_damage(const menu_t *menu) {
  rect_t r = ui_shadow_bounds((rect_t){menu->x, menu->y, menu->width, menu->height}, &ui_shadow_menu);
  kernel_damage(r.x, r.y, r.w, r.h);
}

int menu_width(const menu_t *menu) {
  int width = 120;
  for (int i = 0; i < menu->item_count; ++i) {
    int w = font_text_width(menu->items[i].label, UI_TEXT) + 40;
    if (w > width) width = w;
  }
  return width;
}

void menu_show(menu_t *menu, int x, int y) {
  if (!menu)
    return;
  menu_hide();
  menu->width = menu_width(menu);
  active_menu = menu;
  active_menu->x = x;
  active_menu->y = y;
  active_menu->visible = true;
  active_menu->hover_index = -1;

  menu_damage(menu);
}

void menu_hide(void) {
  if (active_menu) {
    menu_damage(active_menu);
    active_menu->visible = false;
    active_menu = NULL;
    context_owner = NULL;
  }
}

bool menu_is_active(void) { return (active_menu != NULL); }

bool menu_is_context_active(void) { return context_owner != NULL; }

void menu_close_for_window(const struct window *owner) {
  if (owner && context_owner == owner) {
    menu_hide();
  }
}

void menu_show_context(struct window *owner, int x, int y,
                       const menu_context_item_t *items, int count,
                       menu_context_action_t action) {
  if (!owner || !items || !action || count <= 0 || count > MAX_MENU_ITEMS) {
    return;
  }
  menu_hide();
  context_menu.item_count = 0;
  context_menu.width = MENU_WIDTH;
  for (int i = 0; i < count; ++i) {
    menu_add_item(&context_menu, items[i].label, NULL);
    context_items[i] = items[i].action;
  }

  context_menu.width = menu_width(&context_menu);
  rect_t area = wm_work_area();
  int right = area.x + area.w - context_menu.width;
  int bottom = area.y + area.h - context_menu.height;
  x = x > right ? right : x;
  y = y > bottom ? bottom : y;
  menu_show(&context_menu, x < area.x ? area.x : x, y < area.y ? area.y : y);
  context_owner = owner;
  context_action = action;

  serial_print("[MENU] Context x=");
  serial_print_dec((uint32_t)context_menu.x);
  serial_print(" y=");
  serial_print_dec((uint32_t)context_menu.y);
  serial_print(" w=");
  serial_print_dec((uint32_t)context_menu.width);
  serial_print(" h=");
  serial_print_dec((uint32_t)context_menu.height);
  serial_print("\n");
}

void menu_render(gfx_context_t *ctx) {
  if (!active_menu || !active_menu->visible)
    return;

  /* Logic to Physical done by gfx primitives, passes logic coords here */
  int x = active_menu->x;
  int y = active_menu->y;
  int w = active_menu->width;
  int h = active_menu->height;

  ui_shadow(ctx, (rect_t){x, y, w, h}, 12, &ui_shadow_menu);
  ui_round_fill(ctx, (rect_t){x, y, w, h}, 12, UI_PAPER);
  ui_round_ring(ctx, (rect_t){x, y, w, h}, 12, 1, UI_RING);
  for (int i = 0; i < active_menu->item_count; i++) {
    rect_t row = {x + 5, y + MENU_PAD + i * MENU_ITEM_HEIGHT, w - 10, MENU_ITEM_HEIGHT};
    const char *label = active_menu->items[i].label;
    ui_row(ctx, row, i == active_menu->hover_index ? GEMOS_LOOK_CHOSEN : 0, 0);
    font_label(ctx, (rect_t){row.x + 12, row.y, row.w - 20, row.h}, label, UI_TEXT,
               strcmp(label, T("Delete")) ? UI_INK : UI_ERROR, 0);
  }
}

static void menu_highlight(int index) {
  if (index != active_menu->hover_index) {
    active_menu->hover_index = index;
    menu_damage(active_menu);
  }
}

static void menu_activate(int index) {
  if (index < 0 || index >= active_menu->item_count) {
    return;
  }
  struct window *owner = context_owner;
  menu_item_t *item = &active_menu->items[index];
  menu_hide();
  if (owner) {
    context_action(owner, context_items[index]);
  } else if (item->action) {
    item->action();
  } else {
    serial_print("[MENU] Selected: ");
    serial_print(item->label);
    serial_print("\n");
  }
}

bool menu_handle_event(event_t *event) {
  if (!active_menu) {
    return false;
  }

  if (event->type == EVENT_KEY_PRESS) {
    int index = active_menu->hover_index;
    switch (event->data.key.character) {
    case GEMOS_KEY_UP:
      menu_highlight(index > 0 ? index - 1 : active_menu->item_count - 1);
      break;
    case GEMOS_KEY_DOWN:
      menu_highlight(index + 1 < active_menu->item_count ? index + 1 : 0);
      break;
    case GEMOS_KEY_ENTER:
      menu_activate(index);
      break;
    case GEMOS_KEY_ESC:
      menu_hide();
      break;
    }
  } else if (event->type == EVENT_MOUSE_MOVE || event->type == EVENT_MOUSE_CLICK) {
    rect_t area = {active_menu->x, active_menu->y, active_menu->width,
                   active_menu->height};
    int y = event->data.mouse.y;
    bool inside = rect_contains(&area, event->data.mouse.x, y);
    int row = inside && y >= area.y + MENU_PAD ? (y - area.y - MENU_PAD) / MENU_ITEM_HEIGHT : -1;
    if (row >= active_menu->item_count) {
      row = -1;
    }
    if (event->type == EVENT_MOUSE_MOVE) {
      menu_highlight(row);
    } else if (event->data.mouse.button == MOUSE_BUTTON_LEFT) {
      if (inside) {
        menu_activate(row);
      } else {
        menu_hide();
      }
    }
  }
  return true;
}
