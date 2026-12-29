/* The DualSense as the game's controllers. See pad_map.c. */
#ifndef LM3_PAD_MAP_H
#define LM3_PAD_MAP_H
#include <stdint.h>

/* ps5-kit's numbers for the buttons (host/ps5/platform.h) */
enum {
    DS_L3 = 0x2, DS_R3 = 0x4, DS_OPTIONS = 0x8, DS_UP = 0x10, DS_RIGHT = 0x20, DS_DOWN = 0x40, DS_LEFT = 0x80,
    DS_L1 = 0x400, DS_R1 = 0x800, DS_TRIANGLE = 0x1000, DS_CIRCLE = 0x2000, DS_CROSS = 0x4000, DS_SQUARE = 0x8000,
    DS_TOUCH_PAD = 0x100000
};
/* Affogato's (nnpad.h): the Pro Controller's */
enum {
    SW_A = 1 << 0, SW_B = 1 << 1, SW_X = 1 << 2, SW_Y = 1 << 3, SW_L3 = 1 << 4, SW_R3 = 1 << 5, SW_L = 1 << 6, SW_R = 1 << 7,
    SW_ZL = 1 << 8, SW_ZR = 1 << 9, SW_PLUS = 1 << 10, SW_MINUS = 1 << 11, SW_LEFT = 1 << 12, SW_UP = 1 << 13, SW_RIGHT = 1 << 14, SW_DOWN = 1 << 15
};

typedef struct { uint32_t held; float left_x, left_y, right_x, right_y, l2, r2; } Lm3Dual;   /* sticks -1..1, y down; triggers 0..1 */
typedef struct { uint64_t buttons; int lx, ly, rx, ry; } Lm3Pad;                              /* sticks -32767..32767, y up */
typedef struct { int split; uint32_t before; uint64_t since; int done, quiet; } Lm3PadState;  /* all zero at the start */

/* One reading. in_play: the player controls Luigi (no menu). now_ms: any clock that goes forward.
   out[0] is Luigi's controller, out[1] Gooigi's (at rest unless split). Returns 1 when the split was just switched. */
int lm3_pad_map(Lm3PadState *state, const Lm3Dual *in, int in_play, uint64_t now_ms, Lm3Pad out[2]);

#endif
