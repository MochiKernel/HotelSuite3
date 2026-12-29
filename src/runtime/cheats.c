/* The rows of the settings menu's Mods & Cheats tab: Affogato's switches for code mods (nnfs.c), then the cheats here.
   scripts/affogato_patch.py sends pcmenu.c here instead of to nnfs.c. A cheat is off at every start; a mod is as mods.ini has it.
   The addresses are of main 79e5950f (1.4.0) and come from Hotel Luigi's presence.c. */
#include "cheats.h"
#include <stdint.h>
#include <string.h>
#include "runtime.h"
#include "hostrt.h"
#include "log.h"

int mod_switch_mod_count(void);
const char *mod_switch_mod_name(int i);
int mod_switch_mod_get(int i);
int mod_switch_mod_set(int i, int on);

enum { MONEY, CHEATS };
static const char *const names[CHEATS] = {"Cheat: 999,999 money"};
static volatile int on[CHEATS];      /* the menu's thread writes it, the game's main thread reads it */

int lm3_row_count(void) { return mod_switch_mod_count() + CHEATS; }
const char *lm3_row_name(int i) {
    const int cheat = i - mod_switch_mod_count();
    return cheat < 0 ? mod_switch_mod_name(i) : cheat < CHEATS ? names[cheat] : "";
}
int lm3_row_get(int i) {
    const int cheat = i - mod_switch_mod_count();
    return cheat < 0 ? mod_switch_mod_get(i) : cheat < CHEATS && on[cheat];
}
int lm3_row_set(int i, int value) {
    const int cheat = i - mod_switch_mod_count();
    if (cheat < 0) return mod_switch_mod_set(i, value);
    if (cheat >= CHEATS) return 0;
    on[cheat] = value != 0;
    lm3_log("cheats: %s is %s", names[cheat], value ? "on" : "off");
    return 1;
}

int lm3_row_shown(const char *key) {
    static const char *const hidden[] = {
        "window", "size", "vsync", "hdr", "hdr_format", "hdr_paper_white", "hdr_peak", "hdr_gamma", "aspect", "aspect_ratio", "hud_area",      /* the television's */
        "console_mode",      /* always on a television; Internal resolution makes the picture smaller */
        "ray_tracing", "frame_generation", "frame_generator", "frame_generation_hud",      /* a graphics card of a PC, or a faster display */
        "button_prompts", "swap_confirm", "layout", "xbox_buttons", "deadzone", "invert_camera_x", "invert_camera_y",      /* pad_map.c has the buttons */
        "rumble_strength", "hd_rumble", "mash_assist", "kb_controls", "pad_controls",
        "audio_output",      /* audio_ps5.c plays stereo only */
        "mp_status", "multiplayer", "steam_lobby_privacy", "mp_invite", "mp_copy", "mp_join", "mp_leave", "quit"};
    for (size_t i = 0; i < sizeof hidden / sizeof *hidden; i++) if (!strcmp(key, hidden[i])) return 0;
    return 1;
}

void lm3_cheats_tick(void) {
    const uint64_t profile = *(uint64_t *)(uintptr_t)(GUEST_BASE + 0x19d0940);      /* UserProfileManager */
    if (on[MONEY] && profile) *(uint32_t *)(uintptr_t)(profile + 0x38f8) = 999999;      /* mMoneyBalance of the save */
}
