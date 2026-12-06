#ifndef HOSTTEST_KEYBOARD_H
#define HOSTTEST_KEYBOARD_H
#include "main.h"
// Key codes and event bits, copied from the firmware's io/keyboard.h.
#define KEY_UP      1
#define KEY_DOWN    2
#define KEY_LEFT    3
#define KEY_RIGHT   4
#define KEY_ROTARY_INCREMENT 8
#define KEY_ROTARY_DECREMENT 9
#define KEY_FRONT_DOWN       10
#define KEY_FRONT_UP         11
#define KEY_GREEN   13
#define KEY_RED     27
#define KEY_STAR    '*'
#define KEY_HASH    '#'
#define KEY_MOD_DOWN  0x01
#define KEY_MOD_UP    0x02
#define KEY_MOD_LONG  0x04
#define KEY_MOD_PRESS 0x08
#define KEY_MOD_PREVIEW 0x10
#define NO_KEYCODE  { .event = 0, .key = 0 }
typedef struct { char key; uint8_t event; } keyboardCode_t;
#define KEYCHECK_SHORTUP(keys, k)  ((keys.key == k) && ((keys.event & (KEY_MOD_UP | KEY_MOD_LONG)) == KEY_MOD_UP))
#define KEYCHECK_PRESS(keys, k)    ((keys.key == k) && (keys.event & KEY_MOD_PRESS))
#define KEYCHECK_SHORTUP_NUMBER(keys) ((keys.key >='0' && keys.key <='9') && ((keys.event & (KEY_MOD_UP | KEY_MOD_LONG)) == KEY_MOD_UP))
#define KEYCHECK_LONGDOWN(keys, k) ((keys.key == k) && ((keys.event & (KEY_MOD_DOWN | KEY_MOD_LONG)) == (KEY_MOD_DOWN | KEY_MOD_LONG)))
extern volatile bool keypadAlphaEnable;
#endif
