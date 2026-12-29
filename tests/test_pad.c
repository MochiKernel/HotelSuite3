/* pad_ps5.c, with Affogato's headers (build.sh port fetches them) and ps5-kit's controllers played by the test */
#include <windows.h>
#include <stdarg.h>
#include <stdbool.h>
#include "check.h"
#include "nnpad.h"
#include "pad_map.h"

struct pad { uint32_t held, pressed; float left_x, left_y, right_x, right_y, l2, r2; };
static struct pad pads[4];
static uint32_t connected;
static float motor[4][2];
int lm3_in_play = 1;
static void wait_ms(unsigned ms) { usleep(ms * 1000); }   /* pad_ps5.c goes by the real time */

bool pad_open(void) { return connected & 1; }
void pad_poll(struct pad *p) { *p = pads[0]; }
uint32_t pad_players(void) { return connected; }
bool pad_player(int p, struct pad *out) { *out = pads[p]; return connected >> p & 1; }
void pad_player_vibrate(int p, float a, float b) { motor[p][0] = a, motor[p][1] = b; }
void lm3_log(const char *format, ...) { (void)format; }

static uint64_t buttons(int player) {
    NnPadState s;
    wait_ms(10);
    return nnpad_get(player, &s) ? s.buttons : ~0ull;
}
static void hold_sticks(void) {
    pads[0].held = DS_L3 | DS_R3;
    buttons(0);
    wait_ms(1100);
    buttons(0);
    pads[0].held = 0;
    buttons(0);
}

int main(void) {
    CHECK(nnpad_init() && nnpad_present(0) && buttons(0) == 0);     /* a player 1 even before a controller is on */
    connected = 1;
    pads[0].held = DS_SQUARE, pads[0].r2 = 1;
    CHECK(buttons(0) == (SW_X | SW_ZR) && buttons(1) == ~0ull);
    CHECK(nnpad_pad_prompt_button(2) == 3);                         /* X is shown as the left button: Square */

    /* shared */
    pads[0] = (struct pad){0};
    hold_sticks();
    pads[0].held = DS_CIRCLE, pads[0].l2 = 1, pads[0].right_x = 1;
    NnPadState s;
    CHECK(buttons(0) == SW_ZR && buttons(1) == SW_A && nnpad_get(1, &s) && s.lx == 32767);
    nnpad_rumble(0, 0.5f, 0), nnpad_rumble(1, 0.2f, 0.7f);
    CHECK(motor[0][0] == 0.5f && motor[0][1] == 0.7f && motor[1][0] == 0);
    nnpad_rumble(0, 0, 0), nnpad_rumble(1, 0, 0);
    CHECK(motor[0][0] == 0 && motor[0][1] == 0);

    /* put away by the game, until it is used again */
    pads[0] = (struct pad){0};
    buttons(1);
    nnpad_disconnect(1);
    CHECK(!nnpad_present(1));
    pads[0].held = DS_CROSS;
    wait_ms(10);
    CHECK(nnpad_present(1));

    /* a second controller takes player 2 over */
    connected = 3;
    pads[0] = (struct pad){.held = DS_CIRCLE}, pads[1] = (struct pad){.held = DS_TRIANGLE};
    CHECK(buttons(0) == SW_A && buttons(1) == SW_Y);

    /* the controller applet: L + R held already does not count */
    char names[8][64];
    pads[0].held = pads[1].held = DS_L1 | DS_R1;
    CHECK(nnpad_pick(1, NULL) == 0);
    wait_ms(10);
    CHECK(nnpad_pick(2, names) == 0);
    pads[0].held = pads[1].held = 0, wait_ms(10);
    CHECK(nnpad_pick(2, names) == 0);
    pads[1].held = DS_L1 | DS_R1, wait_ms(10);
    CHECK(nnpad_pick(2, names) == 1 && !strcmp(names[0], "Controller 2"));
    pads[0].held = DS_L1 | DS_R1, wait_ms(10);
    CHECK(nnpad_pick(0, names) == 2);

    /* gone again */
    connected = 1, pads[0] = (struct pad){0};
    CHECK(buttons(1) == ~0ull && buttons(0) == 0);
    puts("pad ok");
    return 0;
}
