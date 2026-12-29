/* Affogato's controllers (nnpad.h) on the console's, in place of nnpad_sdl.c and nnpad_renhdrum.c. ps5-kit's platform.c
   reads the DualSenses, pad_map.c decides what they are to the game.

   One controller can be Luigi's and Gooigi's at once (pad_map.c). A second controller, of a second signed-in user, is
   Gooigi's by itself, and then the first is never split. There is no keyboard or mouse, and the settings of nnpad_sdl.c's
   controllers.ini are fixed: the functions that change one say no. */
#include <windows.h>
#include <pthread.h>
#include <stdbool.h>
#include "log.h"
#include "nnpad.h"
#include "pad_map.h"

struct pad { uint32_t held, pressed; float left_x, left_y, right_x, right_y, l2, r2; };     /* ps5-kit's platform.h */
bool pad_open(void);
void pad_poll(struct pad *first);
uint32_t pad_players(void);
bool pad_player(int player, struct pad *pad);
void pad_player_vibrate(int player, float large, float small);

extern int lm3_in_play;                                                                      /* floor_watch.c */

enum { PLAYERS = 4 };
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static Lm3PadState state[PLAYERS];
static Lm3Pad now[PLAYERS];
static int present[PLAYERS], hidden[PLAYERS], split;
static float rumble[PLAYERS][2];
static int picked[PLAYERS], picks, picking, let_go[PLAYERS];                                 /* the controller applet, below */

int nnpad_init(void) {
    static int open = -1;
    if (open < 0) {
        open = pad_open();
        if (!open) lm3_log("pad: no controller yet");
    }
    return 1;                                                                                /* one may still be switched on */
}

static void read_pads(int force) {
    static uint64_t next;
    const uint64_t ms = GetTickCount64();
    if (ms < next && !force) return;
    next = ms + 4;
    struct pad pad;
    pad_poll(&pad);
    const uint32_t there = pad_players();
    for (int p = 0; p < PLAYERS; p++) {
        if (p == 1 && split && !(there & 2)) continue;                                       /* made below, by player 1's */
        present[p] = there >> p & 1;
        memset(&now[p], 0, sizeof now[p]);
        if (!pad_player(p, &pad) || !present[p]) continue;
        const Lm3Dual in = {pad.held, pad.left_x, pad.left_y, pad.right_x, pad.right_y, pad.l2, pad.r2};
        Lm3Pad out[2];
        if (p || there & 2) state[p].split = 0;
        if (lm3_pad_map(&state[p], &in, lm3_in_play, ms, out) && !p && !(there & 2))
            lm3_log("pad: the controller is %s", state[0].split ? "shared: left half Luigi, right half Gooigi" : "whole again");
        now[p] = out[0];
        if (p || there & 2) continue;
        split = state[0].split;
        present[1] = split;
        now[1] = out[1];
    }
    if (there & 2) split = 0;
    for (int p = 0; p < PLAYERS; p++) if (now[p].buttons) hidden[p] = 0;
}
void nnpad_poll(int force) {
    pthread_mutex_lock(&lock);
    read_pads(force);
    pthread_mutex_unlock(&lock);
}

int nnpad_present(int player) {
    nnpad_poll(0);
    return player >= 0 && player < PLAYERS && (present[player] || !player) && !hidden[player];   /* the game always has a player 1 */
}
int nnpad_get(int player, NnPadState *out) {
    memset(out, 0, sizeof *out);
    if (!nnpad_present(player)) return 0;
    pthread_mutex_lock(&lock);
    const Lm3Pad p = now[player];
    pthread_mutex_unlock(&lock);
    out->buttons = p.buttons;
    out->lx = p.lx, out->ly = p.ly, out->rx = p.rx, out->ry = p.ry;
    return 1;
}
int nnpad_get_raw(int player, NnPadState *out) { return nnpad_get(player, out); }
void nnpad_disconnect(int player) { if (player > 0 && player < PLAYERS) hidden[player] = 1; }     /* until it presses something */

/* The controller applet: who wants to play presses L + R. The players keep their numbers, so what counts is how many did. */
int nnpad_pick(int mode, char names[8][64]) {
    enum { L_R = SW_L | SW_R };
    int n = 0;
    nnpad_poll(mode == 1);                                                                   /* what is held at the start has to be known */
    pthread_mutex_lock(&lock);
    if (mode == 1) memset(picked, 0, sizeof picked), memset(let_go, 0, sizeof let_go), picks = 0, picking = 1;
    for (int p = 0; p < PLAYERS; p++) {
        if (!present[p]) { picked[p] = 0; continue; }
        const int down = (now[p].buttons & L_R) == L_R;
        if (!down) let_go[p] = 1;                                                            /* held already: let go first */
        if (picking && down && let_go[p] && !picked[p]) picked[p] = ++picks;
    }
    for (int k = 1; k <= picks && n < 8; k++) for (int p = 0; p < PLAYERS; p++) if (picked[p] == k) {
        if (names) snprintf(names[n], 64, "Controller %d", p + 1);
        n++;
    }
    if (mode <= 0) picking = 0;
    pthread_mutex_unlock(&lock);
    return n;
}

void nnpad_rumble(int player, float low, float high) {
    if (player < 0 || player >= PLAYERS) return;
    pthread_mutex_lock(&lock);
    rumble[player][0] = low, rumble[player][1] = high;
    int to = player;
    if (split && player < 2) {                                                               /* two players' rumble in one controller */
        to = 0;
        low = rumble[0][0] > rumble[1][0] ? rumble[0][0] : rumble[1][0];
        high = rumble[0][1] > rumble[1][1] ? rumble[0][1] : rumble[1][1];
    }
    static float sent[PLAYERS][2];
    if (sent[to][0] != low || sent[to][1] != high) pad_player_vibrate(to, low, high);
    sent[to][0] = low, sent[to][1] = high;
    pthread_mutex_unlock(&lock);
}
int nnpad_rumble_hd(int player, int side, float low, float low_hz, float high, float high_hz) {
    (void)player, (void)side, (void)low, (void)low_hz, (void)high, (void)high_hz;
    return 0;                                                                                /* nnpad_rumble has it */
}
void nnpad_shutdown(void) { for (int p = 0; p < PLAYERS; p++) pad_player_vibrate(p, 0, 0); }

/* ---- the buttons shown on the screen: PlayStation's. pad_map.c has X on Square and Y on Triangle, the other way round from
   where the Switch has them, and a prompt goes by the place of the button. ---- */
int nnpad_button_prompts(void) { return 2; }
int nnpad_prompts_by_letter(void) { return 0; }
int nnpad_menu_swapped(void) { return 0; }
void nnpad_prompts_used(int keyboard) { (void)keyboard; }
int nnpad_xbox_coloured(void) { return 0; }
int nnpad_pad_prompt_button(int button) { return button == 2 ? 3 : button == 3 ? 2 : button >= 0 && button < 16 ? button : -1; }
uint16_t nnpad_pad_bind_mask(int button) { const int b = nnpad_pad_prompt_button(button); return (uint16_t)(b < 0 ? 0 : 1u << b); }
uint64_t nnpad_remap_buttons(uint64_t raw) { return raw; }
const char *nnpad_pro_name(int button) {
    static const char *const names[16] = {"A", "B", "X", "Y", "STICK_L", "STICK_R", "L", "R", "ZL", "ZR", "PLUS", "MINUS", "LEFT", "UP", "RIGHT", "DOWN"};
    return button >= 0 && button < 16 ? names[button] : "";
}

/* ---- settings ---- */
#define FIXED_SETTING(name, value) \
    const char *nnpad_##name##_setting(void) { return value; } \
    int nnpad_##name##_set(const char *to) { (void)to; return 0; }
FIXED_SETTING(prompts, "playstation")
FIXED_SETTING(menu_swap, "off")
FIXED_SETTING(layout, "positional")
FIXED_SETTING(deadzone, "0.10")
FIXED_SETTING(rumble, "1.00")
FIXED_SETTING(hd_rumble, "off")
FIXED_SETTING(invert_camera_x, "off")
FIXED_SETTING(invert_camera_y, "off")
FIXED_SETTING(xbox_buttons, "plain")
FIXED_SETTING(mouse_cam, "off")
FIXED_SETTING(mouse_inv, "off")
void nnpad_mouse_sens_setting(char *out, size_t n) { snprintf(out, n, "1"); }
int nnpad_mouse_sens_set(const char *to) { (void)to; return 0; }
int nnpad_mouse_spin(void) { return 0; }
int nnpad_mouse_spin_set(const char *to) { (void)to; return 0; }
int nnpad_mash_assist(void) { return 0; }
int nnpad_mash_assist_set(const char *to) { (void)to; return 0; }
int nnpad_pad_set_mask(int button, uint16_t mask) { (void)button, (void)mask; return 0; }
int nnpad_pad_bind(int button, int to, int swap) { (void)button, (void)to, (void)swap; return 0; }
int nnpad_pad_reset(void) { return 0; }
unsigned nnpad_bindings_gen(void) { return 0; }

/* ---- keyboard and mouse: none ---- */
int nnpad_keyboard_player(void) { return -1; }
int nnpad_mouse_cfg(float *sensitivity, int *invert) { *sensitivity = 1, *invert = 0; return 0; }
int nnpad_kb_vk(int i) { (void)i; return 0; }
int nnpad_kb_primary_vk(int i) { (void)i; return 0; }
int nnpad_kb_default_vk(int i) { (void)i; return 0; }
int nnpad_kb_set(int i, int key) { (void)i, (void)key; return 0; }
int nnpad_kb_bind_key(int i, int key, int clear) { (void)i, (void)key, (void)clear; return 0; }
int nnpad_kb_bind_slot(int i, int slot, int key) { (void)i, (void)slot, (void)key; return 0; }
int nnpad_kb_is_default(void) { return 1; }
int nnpad_kb_reset(void) { return 0; }
int nnpad_key_vk(const char *name) { (void)name; return 0; }
const char *nnpad_kb_key_name(int i) { return i >= 0 && i < 16 ? nnpad_pro_name(i) : ""; }
void nnpad_vk_name(int key, char *out, size_t n) { (void)key; snprintf(out, n, "none"); }
void nnpad_vk_label(int key, char *out, size_t n) { (void)key; snprintf(out, n, "None"); }
void nnpad_kb_format(int keys, char *out, size_t n, int file) { (void)keys; snprintf(out, n, file ? "none" : "None"); }

int nnpad_tool(int argc, char **argv) { (void)argc, (void)argv; return -1; }                 /* no tool: start the game */
int nnpad_selftest(const NnHidHooks *hooks) { (void)hooks; return 0; }
