#include "check.h"
#include "pad_map.h"

static Lm3PadState s;
static Lm3Pad out[2];
static int step(uint32_t held, int in_play, uint64_t ms) { const Lm3Dual in = {.held = held, .left_y = -1, .right_x = 1}; return lm3_pad_map(&s, &in, in_play, ms, out); }

int main(void) {
    Lm3Dual in = {.r2 = 1};
    lm3_pad_map(&s, &in, 1, 0, out);
    CHECK(out[0].buttons == SW_ZR);
    in = (Lm3Dual){.l2 = 1};
    lm3_pad_map(&s, &in, 1, 0, out);
    CHECK(out[0].buttons == SW_ZL);
    step(DS_CIRCLE, 1, 0), CHECK(out[0].buttons == SW_A && out[0].ly == 32767 && out[0].rx == 32767);
    step(DS_CROSS, 1, 0), CHECK(out[0].buttons == SW_B);   /* the hotel's poster is left with it, in play */
    step(DS_CROSS, 0, 0), CHECK(out[0].buttons == SW_B);
    step(DS_SQUARE, 1, 0), CHECK(out[0].buttons == SW_X);
    step(DS_R3, 1, 0), CHECK(out[0].buttons == SW_R3);

    /* the split: a second, once for each press, and neither stick button reaches the game */
    step(DS_L3, 1, 1000);
    CHECK(!step(DS_L3 | DS_R3, 1, 1100) && !s.split && !(out[0].buttons & (SW_L3 | SW_R3)));
    CHECK(!step(DS_L3 | DS_R3, 1, 2099) && !s.split);
    CHECK(step(DS_L3 | DS_R3, 1, 2100) && s.split);
    CHECK(!step(DS_L3 | DS_R3, 1, 9000) && s.split);
    step(DS_R3, 1, 9100), CHECK(!out[0].buttons && !out[1].buttons);
    step(0, 1, 9200);

    step(DS_L1 | DS_CIRCLE | DS_SQUARE | DS_DOWN, 1, 9300);
    CHECK(out[0].buttons == (SW_A | SW_ZL) && out[1].buttons == (SW_A | SW_X));
    CHECK(out[0].ly == 32767 && !out[0].rx && out[1].lx == 32767);
    step(DS_CIRCLE | DS_DOWN | DS_TOUCH_PAD, 0, 9400);     /* a menu: all player 1's but the touch pad */
    CHECK(out[0].buttons == (SW_A | SW_DOWN) && out[1].buttons == (SW_L | SW_R));

    step(DS_L3 | DS_R3, 1, 10000);
    CHECK(step(DS_L3 | DS_R3, 1, 11000) && !s.split);
    /* let go too early: nothing */
    step(0, 1, 11100), step(DS_L3 | DS_R3, 1, 12000), step(DS_L3, 1, 12500);
    CHECK(!step(DS_L3 | DS_R3, 1, 13100) && !s.split);
    puts("pad_map: ok");
}
