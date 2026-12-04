#include "keyboard.h"
#include <gemos/canvas_abi.h>
#include "../include/io.h"
#include "../kernel/include/event.h"
#include "../kernel/isr.h"
#include "pic.h"
#include "serial.h"

#define KBD_DATA_PORT 0x60

/* Scancodes for modifiers */
#define SC_LSHIFT_PRESS 0x2A
#define SC_RSHIFT_PRESS 0x36
#define SC_LCTRL_PRESS 0x1D
#define SC_LALT_PRESS 0x38
#define SC_CAPSLOCK 0x3A

/* Modifier state (0 = off, 1 = on) */
static int shift_pressed = 0;
static int ctrl_pressed = 0;
static int alt_pressed = 0;
static int caps_lock = 0;

/* Lowercase scancode map (Scancode Set 1) */
static const uint8_t scancode_lower[128] = {
    0,   GEMOS_KEY_ESC, '1', '2', '3', '4', '5', '6',
    '7', '8', '9', '0', '-', '=', GEMOS_KEY_BACKSPACE, '\t',
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i',
    'o', 'p', '[', ']', GEMOS_KEY_ENTER, 0, /* Ctrl */
    'a', 's', 'd', 'f', 'g', 'h', 'j', 'k',
    'l', ';', '\'', '`', 0, /* Left Shift */
    '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm',
    ',', '.', '/', 0, /* Right Shift */
    '*', 0, /* Alt */
    GEMOS_KEY_SPACE, 0, /* Caps Lock */
    [0x3C] = GEMOS_KEY_F2,
};

/* Uppercase/shifted scancode map */
static const uint8_t scancode_upper[128] = {
    0,   GEMOS_KEY_ESC, '!', '@', '#', '$', '%', '^',
    '&', '*', '(', ')', '_', '+', GEMOS_KEY_BACKSPACE, '\t',
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I',
    'O', 'P', '{', '}', GEMOS_KEY_ENTER, 0, /* Ctrl */
    'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K',
    'L', ':', '"', '~', 0, /* Left Shift */
    '|', 'Z', 'X', 'C', 'V', 'B', 'N', 'M',
    '<', '>', '?', 0, /* Right Shift */
    '*', 0, /* Alt */
    GEMOS_KEY_SPACE, 0, /* Caps Lock */
    [0x3C] = GEMOS_KEY_F2,
};

static uint32_t keyboard_modifiers(void) {
  uint32_t modifiers = 0;

  if (ctrl_pressed) {
    modifiers |= GEMOS_KEYMOD_CTRL;
  }
  if (shift_pressed) {
    modifiers |= GEMOS_KEYMOD_SHIFT;
  }
  if (alt_pressed & 1) {
    modifiers |= GEMOS_KEYMOD_ALT;
  }

  if (alt_pressed & 2) {
    modifiers |= GEMOS_KEYMOD_ALTGR;
  }
  return modifiers;
}

uint32_t keyboard_held_modifiers(void) { return keyboard_modifiers(); }

static uint32_t extended_character(uint8_t code) {
  switch (code) {
  case 0x48: return GEMOS_KEY_UP;
  case 0x50: return GEMOS_KEY_DOWN;
  case 0x4b: return GEMOS_KEY_LEFT;
  case 0x4d: return GEMOS_KEY_RIGHT;
  case 0x47: return GEMOS_KEY_HOME;
  case 0x4f: return GEMOS_KEY_END;
  case 0x49: return GEMOS_KEY_PAGE_UP;
  case 0x51: return GEMOS_KEY_PAGE_DOWN;
  case 0x53: return GEMOS_KEY_DELETE;
  case 0x1c: return GEMOS_KEY_ENTER;
  case 0x35: return '/';
  default: return 0;
  }
}

static uint16_t polish_letter(uint8_t lower, int upper) {
  static const uint16_t polish[26][2] = {
      ['a' - 'a'] = {0x105, 0x104}, ['c' - 'a'] = {0x107, 0x106},
      ['e' - 'a'] = {0x119, 0x118}, ['l' - 'a'] = {0x142, 0x141},
      ['n' - 'a'] = {0x144, 0x143}, ['o' - 'a'] = {0xf3, 0xd3},
      ['s' - 'a'] = {0x15b, 0x15a}, ['x' - 'a'] = {0x17a, 0x179},
      ['z' - 'a'] = {0x17c, 0x17b},
  };
  return polish[lower - 'a'][upper];
}

static void update_held(int *state, int bit, int down) {
  if (down) *state |= bit;
  else *state &= ~bit;
}

void keyboard_callback(registers_t *regs) {
  (void)regs;
  uint8_t scancode = inb(KBD_DATA_PORT);
  static int extended;
  static int pause_bytes;

  if (pause_bytes) {
    --pause_bytes;
    return;
  }
  if (scancode == 0xE1) {
    pause_bytes = 5;
    extended = 0;
    return;
  }
  if (scancode == 0xE0) {
    extended = 1;
    return;
  }

  uint8_t code = scancode & 0x7f;
  int down = !(scancode & 0x80);
  if (!extended && (code == SC_LSHIFT_PRESS || code == SC_RSHIFT_PRESS))
    update_held(&shift_pressed, code == SC_LSHIFT_PRESS ? 1 : 2, down);
  if (code == SC_LCTRL_PRESS) update_held(&ctrl_pressed, extended ? 2 : 1, down);
  if (code == SC_LALT_PRESS) update_held(&alt_pressed, extended ? 2 : 1, down);
  if (!extended && code == SC_CAPSLOCK && down) caps_lock = !caps_lock;

  uint8_t lower = scancode_lower[code];
  int letter = lower >= 'a' && lower <= 'z';
  int upper = (shift_pressed != 0) ^ (letter && caps_lock);
  uint32_t character = extended ? extended_character(code) : upper ? scancode_upper[code] : lower;
  if (!extended && letter && (alt_pressed & 2) && !(alt_pressed & 1) && !ctrl_pressed) {
    character = polish_letter(lower, upper);
  }
  event_t ev = {0};
  ev.type = down ? EVENT_KEY_PRESS : EVENT_KEY_RELEASE;
  ev.data.key.key_code = code | (extended ? GEMOS_CANVAS_SCAN_EXTENDED : 0U);
  ev.data.key.character = character;
  ev.data.key.modifiers = keyboard_modifiers();
  event_push(ev);
  extended = 0;
}

void init_keyboard(void) {
  register_interrupt_handler(33, keyboard_callback);
  pic_clear_mask(1);
  serial_print("[KBD] Driver initialized (IRQ1)\n");
}
