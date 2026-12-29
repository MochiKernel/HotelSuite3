/* The DualSense as the game's controllers.

   Whole controller                         Two players: hold L3 + R3 for a second, again to go back
     R2       vacuum (ZR)                                  left half: Luigi      right half: Gooigi
     L2       blow (ZL), both: burst          move         left stick            right stick
     Circle   Strobulb (A)                    vacuum       L2                    R2
     Cross    back (B), in play too: what     Strobulb     L1, d-pad right       R1, Circle
              Luigi looks at is left with it  blow         d-pad down            Cross
     Square   Dark-Light (X)                  Dark-Light   d-pad left            Square
     Triangle Suction Shot (Y)                Suction Shot d-pad up              Triangle
     R3       Gooigi                          pause        Options
     L1, R1   L, R                            L + R (join)                       touch pad
     Options +, touch pad -

   Each half has one stick, so while split nobody can aim apart from where they walk. In menus the whole controller is
   player 1's again (and back is there only then: switch back to leave what Luigi looks at), except the touch pad, which stays player 2's: the game may ask a new player for L + R. */
#include "pad_map.h"
#include <string.h>

enum { HOLD_MS = 1000 };
#define BOTH_STICKS (uint32_t)(DS_L3 | DS_R3)
struct pair { uint32_t from, to; };

static uint64_t map(uint32_t held, const struct pair *pairs, int n) {
    uint64_t to = 0;
    for (int i = 0; i < n; i++) if (held & pairs[i].from) to |= pairs[i].to;
    return to;
}
#define MAP(held, pairs) map(held, pairs, (int)(sizeof pairs / sizeof *pairs))

static int axis(float v) { return (int)((v < -1 ? -1 : v > 1 ? 1 : v) * 32767.0f); }

static uint64_t whole(const Lm3Dual *in) {
    static const struct pair pairs[] = {
        {DS_CIRCLE, SW_A}, {DS_CROSS, SW_B}, {DS_SQUARE, SW_X}, {DS_TRIANGLE, SW_Y}, {DS_L3, SW_L3}, {DS_R3, SW_R3}, {DS_L1, SW_L}, {DS_R1, SW_R},
        {DS_OPTIONS, SW_PLUS}, {DS_TOUCH_PAD, SW_MINUS}, {DS_LEFT, SW_LEFT}, {DS_UP, SW_UP}, {DS_RIGHT, SW_RIGHT}, {DS_DOWN, SW_DOWN}};
    uint64_t to = MAP(in->held, pairs);
    if (in->l2 > 0.25f) to |= SW_ZL;
    if (in->r2 > 0.25f) to |= SW_ZR;
    return to;
}

int lm3_pad_map(Lm3PadState *s, const Lm3Dual *in, int in_play, uint64_t now_ms, Lm3Pad out[2]) {
    static const struct pair left[] = {
        {DS_L1 | DS_RIGHT, SW_A}, {DS_DOWN, SW_ZL}, {DS_LEFT, SW_X}, {DS_UP, SW_Y}, {DS_OPTIONS, SW_PLUS}};
    static const struct pair right[] = {
        {DS_R1 | DS_CIRCLE, SW_A}, {DS_CROSS, SW_ZL}, {DS_SQUARE, SW_X}, {DS_TRIANGLE, SW_Y}, {DS_TOUCH_PAD, SW_L | SW_R}};
    Lm3Dual pad = *in;
    int switched = 0;
    memset(out, 0, 2 * sizeof *out);

    if ((pad.held & BOTH_STICKS) == BOTH_STICKS) {
        if ((s->before & BOTH_STICKS) != BOTH_STICKS) s->since = now_ms, s->done = 0;
        else if (!s->done && now_ms - s->since >= HOLD_MS) s->split = !s->split, s->done = switched = 1;
        s->quiet = 1;
    }
    s->before = pad.held;
    if (!(pad.held & BOTH_STICKS)) s->quiet = 0;
    if (s->quiet) pad.held &= ~BOTH_STICKS;   /* until both are let go, so that the shortcut does not also call Gooigi */

    if (!s->split || !in_play) {
        if (s->split) {
            if (pad.held & DS_TOUCH_PAD) out[1].buttons = SW_L | SW_R;
            pad.held &= ~(uint32_t)DS_TOUCH_PAD;
        }
        out[0] = (Lm3Pad){whole(&pad), axis(pad.left_x), axis(-pad.left_y), axis(pad.right_x), axis(-pad.right_y)};
        return switched;
    }
    out[0] = (Lm3Pad){MAP(pad.held, left) | (pad.l2 > 0.25f ? SW_ZR : 0), axis(pad.left_x), axis(-pad.left_y), 0, 0};
    out[1] = (Lm3Pad){MAP(pad.held, right) | (pad.r2 > 0.25f ? SW_ZR : 0), axis(pad.right_x), axis(-pad.right_y), 0, 0};
    return switched;
}
